"""Validate Turnip replay receipts. Timing is input-to-readback, never scanout."""
import argparse
from math import ceil, isfinite, log10
from pathlib import Path
import re

COLUMNS = ("i,record_ms,worker_ms,output_ms,total_ms,drain_ms,grid,source,"
           "residual,display,interval_ms,from_due_ms,locked")


def summarize(path):
    text = Path(path).read_text(encoding="utf-8")
    if "FAIL:" in text or text.count(COLUMNS) != 1:
        raise ValueError("failed or ambiguous replay")

    def one(pattern):
        hits = re.findall(pattern, text, re.M)
        if len(hits) != 1:
            raise ValueError(pattern)
        return hits[0]

    driver = one(r"^driver=18 name=turnip Mesa driver info=(.+) gpu=Turnip .+$")
    profile, frames, paced, depth, locked = one(
        r"^profile=((?:npu|lite|off)(?:60j?|queue)?(?:m69)?|sr(?:npu(?:wait)?|off|lite|full|limited)(?:60j?)?) "
        r"frames=(\d+) paced=([01]) depth=([12]) phase_fixture=([01])$")
    # Existing receipts predate 2x support and only used 1280x720.
    geometry, temporal_detail, continuous = "1280x720", "0", ""
    if re.search(r"^input=", text, re.M):
        geometry, temporal_detail, continuous = one(
            r"^input=([1-9]\d{1,3}x[1-9]\d{1,3}) output=1920x1080 temporal_detail=([01])( continuous=1)?$")
        width, height = map(int, geometry.split("x"))
        fixed = geometry in ("960x540", "1280x720")
        if (not 64 <= width <= 1920 or not 64 <= height <= 1080 or
                geometry == "1920x1080" or bool(continuous) == fixed):
            raise ValueError("unexpected fixed or continuous input")
        if len(re.findall(r"^input=", text, re.M)) != 1 or int(temporal_detail) > int(locked):
            raise ValueError("geometry or detail mismatch")
    direct = profile.startswith("sr")
    if profile.startswith("srlimited") and "ZeroSR GPU Grid unavailable" not in text:
        raise ValueError("missing GPU feature rejection")
    htp = profile.startswith(("npu", "srnpu"))
    gpu = profile.startswith(("lite", "srlite", "srfull"))
    if (int(locked) != ("60j" in profile) or int(paced) != ("60" in profile)
            or int(depth) != 1 + int(not direct and ("queue" in profile or paced == "1"))):
        raise ValueError("profile mismatch")
    unit, n = one(r"^PASS (frames|pairs)=(\d+)$")
    if (unit == "frames") != direct:
        raise ValueError("wrong completion type")
    count = int(n)
    grid, drains, skips = map(int, one(r"^grid=(\d+) drains=(\d+) skips_including_warmup=(\d+)$"))
    sample, detail, lock = map(int, one(r"^sample=(\d+) grid=([01]) locked=([01])$"))
    if not 4 <= int(frames) <= 128 or sample != 15 % int(frames) or lock != int(locked):
        raise ValueError("invalid warm-up sample")
    capture = {}
    if continuous and htp:
        completed = int(one(r"^packed_completed=([1-9]\d*)$"))
        if len(re.findall(r"^packed_completed=", text, re.M)) != 1 or not grid <= completed <= count + 32:
            raise ValueError("packed completion count mismatch")
        capture["packed_completed"] = completed
    elif re.search(r"^packed_completed=", text, re.M):
        raise ValueError("unexpected packed response")
    if re.search(r"^sequence=", text, re.M):
        length, first, mask = map(int, one(r"^sequence=(\d+) first=(\d+) grid_bits=(\d+)$"))
        if (len(re.findall(r"^sequence=", text, re.M)) != 1 or int(locked) or
                length != 12 or first != 12 or first+length > int(frames)
                or mask >= 1 << length or ((mask >> (sample-first)) & 1) != detail
                or (not htp and mask != ((1 << length)-1 if gpu else 0))):
            raise ValueError("invalid quality sequence")
        capture.update(sequence=length, first=first, grid_bits=mask)
    delay = 1
    if re.search(r"^same_source\b", text, re.M):
        current = one(r"^same_source requested=1 submitted=([1-9]\d*)$")
        early = one(r"^early_fold requested=1 submitted=([1-9]\d*)$")
        if (not profile.startswith("npu") or current != early or int(current) > count + 32
                or len(re.findall(r"^(?:early_fold|same_source)\b", text, re.M)) != 2):
            raise ValueError("wrong current-source receipt")
        delay = 0
        capture.update(same_source=1, current_prefixes=int(current))
    if re.search(r"^async_source\b", text, re.M):
        enabled, submitted, hits, misses = map(int, one(
            r"^async_source requested=1 enabled=([01]) submitted=(\d+) applied=(\d+) missed=(\d+)$"))
        if (delay or len(re.findall(r"^async_source\b", text, re.M)) != 1
                or enabled != int(submitted > 0) or submitted > capture["current_prefixes"]
                or hits + misses != submitted or (enabled and not grid <= hits <= grid + 32)
                or hits > capture.get("packed_completed", count + 32)):
            raise ValueError("wrong timeline receipt")
        capture.update(async_source=enabled, timeline_submissions=submitted,
                       timeline_applied=hits, timeline_missed=misses)
    rows = []
    for line in text.splitlines():
        if not re.match(r"^\d+,", line):
            continue
        row = list(map(float, line.split(",")))
        i, record, worker, output, total, drain, used, source, residual, display, interval, age, phase = row
        if (not all(isfinite(x) and x >= 0 for x in row) or i != len(rows)
                or not interval or not total or abs(total-record-worker-output) > .001
                or used not in (0, 1) or phase != int(locked) or drain):
            raise ValueError("invalid timing or phase")
        if direct and worker:
            raise ValueError("unexpected FG time")
        if htp:
            if (not display or display + delay != source or residual != used * display
                    or not source.is_integer() or (rows and rows[-1][7] + 1 != source)):
                raise ValueError("wrong source")
        elif residual or display or used != gpu:
            raise ValueError("unexpected spatial backend")
        rows.append(row)
    if len(rows) != count or count < 2 or drains or grid != sum(x[6] for x in rows):
        raise ValueError("count, drain or coverage mismatch")

    def q(col, pct):
        return sorted(x[col] for x in rows)[ceil(pct*count/100)-1]

    return dict(driver=driver, profile=profile, inputs=int(frames), **{unit:count},
                input_size=geometry, temporal_detail=int(temporal_detail), **capture,
                paced=int(paced), depth=int(depth), phase_fixture=int(locked),
                used=grid, dropped=count-grid if htp else 0, drains=drains,
                skips_with_warmup=skips, sample=sample, sample_grid=detail,
                record50=q(1, 50), record95=q(1, 95), total50=q(4, 50), total95=q(4, 95),
                interval50=q(10, 50), interval95=q(10, 95), interval_max=q(10, 100),
                due95=q(11, 95), due_max=q(11, 100),
                over_two_periods=sum(x[11] > 100/3 for x in rows),
                over_one_period=sum(x[4] > 50/3 for x in rows))


def score(path, stats, reference):
    import numpy as np
    if stats["phase_fixture"]:
        raise ValueError("no quality score for invented phase records")
    if "sequence" in stats:
        return score_sequence(path, stats, reference)
    base = stats["sample"] * 2
    if base < 2:
        raise ValueError("sample spans wrap")
    ref = np.memmap(reference, mode="r", dtype=np.uint8).reshape(-1, 1080, 1920, 4)
    if len(ref) != stats["inputs"] * 2:
        raise ValueError("unexpected reference length")
    results = {}
    images = [("real", base)]
    if "pairs" in stats:
        images.append(("mid", base-1))
    for image, target in images:
        raw = path.with_name(f'{stats["profile"]}-{image}.rgba')
        rgb = np.fromfile(raw, dtype=np.uint8).reshape(1080, 1920, 4)[..., :3].astype(np.float32)
        for k in (target-1, target, target+1):
            mse = np.mean((rgb - ref[k, ..., :3]) ** 2, dtype=np.float64)
            results[f"{image}_{k}"] = 10 * log10(65025 / mse) if mse else float("inf")
    return results


def compare_window(reference, outputs, first):
    """RGB error on real and intermediate pictures, plus error in adjacent RGB changes."""
    import numpy as np
    n = len(outputs["real"])
    if (n < 1 or first < 1 or 2*(first+n) > len(reference)
            or set(outputs) not in ({"real"}, {"real", "mid"})
            or reference.ndim != 4 or reference.shape[-1] < 3 or reference.dtype != np.uint8
            or any(len(x) != n or x.dtype != np.uint8 or x.shape[1:] != reference.shape[1:]
                   for x in outputs.values())):
        raise ValueError("misaligned window")
    result = {key: [] for key in outputs}
    prev = None
    changes = []
    for i in range(n):
        for key in (("mid", "real") if "mid" in outputs else ("real",)):
            target = 2*(first+i) - (key == "mid")
            rgb = outputs[key][i, ..., :3].astype(np.int16)
            err = rgb - reference[target, ..., :3]
            mae = float(np.abs(err).mean())
            mse = float(np.square(err, dtype=np.float32).mean(dtype=np.float64))
            neighbors = [np.abs(rgb - reference[k, ..., :3]).mean() for k in (target-1, target+1)]
            result[key].append(dict(target=target, mae=mae, mse=mse,
                                    neighbor_margin=float(min(neighbors)-mae)))
            if prev is not None:
                changes.append(float(np.abs(err - prev).mean()))
            prev = err
    # One pooled RGB MSE for each role. Keep exact matches representable in JSON.
    for key, rows in list(result.items()):
        avg = sum(r["mse"] for r in rows) / n
        result[key] = dict(frames=rows, psnr=10*log10(65025/avg) if avg else None,
                           mae=sum(r["mae"] for r in rows)/n,
                           closer_than_neighbors=sum(r["neighbor_margin"] > 0 for r in rows))
    if changes:
        result["change_mae"] = sum(changes)/len(changes)
        result["change_hz"] = 120 if "mid" in outputs else 60
    return result


def score_sequence(path, stats, reference):
    import numpy as np
    if stats["phase_fixture"] or "sequence" not in stats:
        raise ValueError("requires a real, unjittered sequence")
    def frames(file, count):
        return np.memmap(file, mode="r", dtype=np.uint8).reshape(count, 1080, 1920, 4)
    names = ("real", "mid") if "pairs" in stats else ("real",)
    outputs = {name: frames(path.with_name(f'{stats["profile"]}-{name}.rgba'), stats["sequence"])
               for name in names}
    return compare_window(frames(reference, stats["inputs"]*2), outputs, stats["first"])


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("directory", type=Path)
    ap.add_argument("--reference", type=Path)
    args = ap.parse_args()
    for file in sorted(args.directory.glob("*.log")):
        stats = summarize(file)
        print(stats)
        if args.reference and not stats["phase_fixture"]:
            print(score(file, stats, args.reference))
