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
        r"^profile=((?:npu|lite|off)(?:60j?|queue)?(?:m69)?) frames=(\d+) paced=([01]) depth=([12]) phase_fixture=([01])$")
    paired = profile.startswith("npu")
    if (int(locked) != ("60j" in profile) or int(paced) != ("60" in profile)
            or int(depth) != 1 + int("queue" in profile or paced == "1")):
        raise ValueError("profile mismatch")
    count = int(one(r"^PASS pairs=(\d+)$"))
    grid, drains, skips = map(int, one(r"^grid=(\d+) drains=(\d+) skips_including_warmup=(\d+)$"))
    sample, detail, lock = map(int, one(r"^sample=(\d+) grid=([01]) locked=([01])$"))
    if not 4 <= int(frames) <= 128 or sample != 15 % int(frames) or lock != int(locked):
        raise ValueError("invalid warm-up sample")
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
        if paired:
            if (not display or display + 1 != source or residual != used * display
                    or not source.is_integer() or (rows and rows[-1][7] + 1 != source)):
                raise ValueError("wrong source")
        elif residual or display or used != profile.startswith("lite"):
            raise ValueError("unexpected spatial backend")
        rows.append(row)
    if len(rows) != count or count < 2 or drains or grid != sum(x[6] for x in rows):
        raise ValueError("count, drain or coverage mismatch")

    def q(col, pct):
        return sorted(x[col] for x in rows)[ceil(pct*count/100)-1]

    return dict(driver=driver, profile=profile, inputs=int(frames), pairs=count,
                paced=int(paced), depth=int(depth), phase_fixture=int(locked),
                used=grid, dropped=count-grid if paired else 0, drains=drains,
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
    base = stats["sample"] * 2
    if base < 2:
        raise ValueError("sample spans wrap")
    ref = np.memmap(reference, mode="r", dtype=np.uint8).reshape(-1, 1080, 1920, 4)
    if len(ref) != stats["inputs"] * 2:
        raise ValueError("unexpected reference length")
    results = {}
    for image, target in (("real", base), ("mid", base-1)):
        raw = path.with_name(f'{stats["profile"]}-{image}.rgba')
        rgb = np.fromfile(raw, dtype=np.uint8).reshape(1080, 1920, 4)[..., :3].astype(np.float32)
        for k in (target-1, target, target+1):
            mse = np.mean((rgb - ref[k, ..., :3]) ** 2, dtype=np.float64)
            results[f"{image}_{k}"] = 10 * log10(65025 / mse) if mse else float("inf")
    return results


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
