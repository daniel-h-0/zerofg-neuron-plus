"""Recheck the balanced v73 ABBA replay locally. Print aggregates only."""
import argparse
import json
from pathlib import Path
import re
import sys
from types import SimpleNamespace

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from receipts import PINS, dist
from score import (WORKER, analytic_regions, check, read, region_ids, score,
                   sha, summarize, verify_runs)
from verify import Adapter, picture

# Family, readback layout, wall-clock suffixes, run prefixes and logs, in order.
RUNS = (
    ("pair", "pair", "232045 232059 232113 232127", "6093a000 0f2701ef df83e086 282d544a", ("3-2-70",)),
    ("plain", "sequence", "232155 232218 232239 232301", "b2c62be9 c4994ea2 5eff76b4 8fff1c03",
     ("npu60", "npu60m69")),
    ("rgss", "single", "232345 232355 232404 232413", "c5be2aaf 53c3e6bd 82e668aa 495bb10b", ("npu60j",)),
)
KIT = "4f3d635afec5e6efcc82f500ed161ad08ab240165a9160eb06c8e8c816a5f7a0"
FIXTURE = "c1d1a5e3e37c1e2bce474ae707dfcf55a177a6a7a4b8d16588e91713a1f6fa7c"
DRIVER = "ae808df4c4377d61087b12523500593a57af52c82f42373d610371fa0d15c4c8"
SCALAR = "4da7815b1e8756374d46fe7c4a5dad70c8428ddff01b9eaf63d099ee96d068e5"


def sums(path):
    lines = path.read_text().splitlines()
    files = {name: digest for digest, name in (line.split("  ", 1) for line in lines)}
    check(len(files) == len(lines), "duplicate payload entry")
    return files


def receipts(args, family, times, ids, cases, pins):
    runs = []
    common = None
    for arm, time, tag in zip("ABBA", times.split(), ids.split(), strict=True):
        [d] = (args.kit/arm).glob("run-"+tag+"*")
        check((d/"after.txt").is_file(), "unfinished "+tag)
        log = args.wrappers/f"hud2-{family}-{arm}-{time}.txt"
        lines = log.read_text().splitlines()
        record = lines[0].replace("\\", "/")
        check(record.startswith("Local records: ") and record.endswith(f"/balanced-ready/{arm}/{d.name}")
              and lines.count("verified") == lines.count("removed") == 1
              and lines.count("PASS pairs=96") == len(cases), "wrong wrapper "+tag)
        for when in ("before", "after"):
            state = (d/(when+".txt")).read_text().splitlines()
            [ready] = [s for s in state if s.startswith("ready boot=")]
            [beat] = [s for s in state if s.startswith("-- beat ")]
            check("cdsp=running" in beat and beat in lines and lines.count(ready) == 2
                  and ready.endswith("delay=0"), "state change "+tag)
        files = sums(d/"payload/sums")
        check(files.pop(WORKER) == pins[arm+"/"+WORKER], "wrong active worker")
        for f in ("neuron_fg/owner1080", "npu_sr/zsr_npud", "npu_sr/ctx/zerosr15_opt3.ctx",
                  "pair_probe" if family == "pair" else "turnip_replay"):
            check(files[f] == pins[arm+"/"+f], "wrong deployed "+f)
        check(common is None or common == files, "other payload changed")
        common = files
        if family != "pair":
            check((d/"driver.txt").read_text().split()[-1] == DRIVER and
                  "driver/libvulkan_freedreno.so: OK" in lines, "driver")
        runs.append(d)
    return runs


def windows(rows, pair):
    check(rows.shape == (96, 7 if pair else 13) and np.isfinite(rows).all()
          and rows.min() >= 0 and np.array_equal(rows[:, 0], np.arange(96)), "invalid timing rows")
    cols = dict(fg=3, service=4, loop=6) if pair else dict(worker=2, interval=10, due=11)
    if pair:
        check((rows[:, 3] <= rows[:, 4]).all() and
              np.max(np.abs(rows[:, 4]+rows[:, 5]-rows[:, 6])) < .001, "pair timing")
    def stats(part):
        # Median, nearest-rank p95 and max. A single long interval isn't a missing pair.
        result = {k: [*dist(part[:, c]), float(part[:, c].max())] for k, c in cols.items()}
        result["over"] = int(np.sum(part[:, 6 if pair else 11] > (50 if pair else 100)/3))
        if not pair:
            result["interval_over_period"] = int(np.sum(part[:, 10] > 50/3))
        return result
    return dict(all=stats(rows), first32=stats(rows[:32]), last64=stats(rows[32:]))


def timing(d, case):
    pair = case == "3-2-70"
    log = d/(case+".log")
    text = log.read_text(encoding="utf8")
    lines = text.splitlines()
    calls = 104 if pair else 126
    check(lines.count("PASS pairs=96") == 1 and "FAIL" not in text and
          f"local calls={calls} reloads=0 losses=0" in lines, "delivery")
    [service] = re.findall(rf"^link complete rpc={calls} total_ns=\d+ service_ns=(\d+) ", text, re.M)
    [load] = re.findall(r"loaded cached zerosr15 .* in ([\d.]+) ms,", text)
    values = np.array([[float(v) for v in s.split(",")] for s in lines if re.match(r"^\d+,", s)])
    out = dict(run=d.name[4:12], log=sha(log), graph_load_ms=float(load),
               owner_ms=int(service)/calls/1e6, **windows(values, pair))
    if pair:
        check("i,execute_us,unfold_us,fg_ms,service_ms,prepare_ms,loop_ms" in lines and
              "residual_layout_verified=2073600" in lines and
              re.search(r"^residual_non_neutral=[1-9]", text, re.M) and
              text.count("sample=mid.rgba") == 8, "pair capture")
        [first] = re.findall(r"^HTP ready (\d+) us \+ (\d+) us$", text, re.M)
        out["initial_htp_us"] = list(map(int, first))
        out["slowest_loop"] = values[values[:, 6].argmax()].tolist()
    else:
        t = summarize(log)
        mode = 69 if case == "npu60m69" else 70
        check(t["paced"] == 1 and t["depth"] == 2 and t["phase_fixture"] == int(case == "npu60j")
              and t["sample"] == 15 and t["sample_grid"] == 1 and t.get("grid_bits", 4095) == 4095
              and not t["temporal_detail"] and t["used"] == 96 and not t["skips_with_warmup"]
              and not t["drains"] and "same_source" not in text and "early_fold" not in text
              and f"mode={mode} workers=4 corner=1 VTCM=pair" in text, "coverage or profile")
        out.update(real=sha(d/(case+"-real.rgba")), used=t["used"], skips=t["skips_with_warmup"])
        if case == "npu60j":
            [votes] = re.findall(r"^probe_done=0 clean_votes=0 low_votes=(\d+)$", text, re.M)
            out.update(low_votes=int(votes), peak_interval_row=int(values[:, 10].argmax()),
                       peak_due_row=int(values[:, 11].argmax()), peak_record_row=int(values[:, 1].argmax()),
                       record_ms=dist(values[:, 1])+[float(values[:, 1].max())])
    return out


def harm(a, b, ref, masks):
    idx = np.flatnonzero(np.any(a != b, axis=2))
    def rgb(x):
        return x.reshape(-1, 4)[idx, :3].astype("i2")
    target = rgb(ref)
    delta = (np.abs(rgb(b)-target) - np.abs(rgb(a)-target)).sum(axis=1)
    outside = np.ones(len(idx), bool)
    for key in ("compass", "counter", "solid", "translucent"):
        outside &= ~np.isin(idx, masks[key], kind="sort")
    halo = np.isin(idx, np.concatenate([v for k, v in masks.items() if k.endswith("_halo")]), kind="sort")
    return dict(better=int((delta < 0).sum()), worse=int((delta > 0).sum()), tied=int((delta == 0).sum()),
                outside=int(outside.sum()), halo=int(halo.sum()), halo_worse=int((halo & (delta > 0)).sum()),
                worst_pixel=float(delta.max(initial=0)/3))


def aggregate(rows):
    def metric(name):
        base = sum(row["regions"][name]["base"] for row in rows)
        count = sum(row["regions"][name]["pixels"] for row in rows)
        edits = sum(row["variants"]["B"]["edits"][name] for row in rows)
        diff = sum(row["variants"]["B"]["regions"][name] for row in rows)
        return [base/(3*count), (base+diff)/(3*count), edits]
    return dict(labels=[row["label"] for row in rows],
                compass=metric("compass_ink"), counter=metric("counter_ink"),
                worst_pixel=max(row["harm"]["worst_pixel"] for row in rows),
                worst_patch=max(row["variants"]["B"]["worst"] for row in rows)/3072,
                **{k: sum(row["harm"][k] for row in rows)
                   for k in ("better", "worse", "tied", "outside", "halo", "halo_worse")},
                **{k: sum(row["variants"]["B"][k] for row in rows) for k in ("changed", "fixed", "new")})


def restart(library, real, a, b):
    # Endpoint 11 is absent. Drop the first midpoint, start at 12 and rebuild history.
    check(sha(library) == SCALAR, "wrong local scalar adapter")
    adapter = Adapter(library)
    result = []
    for i in range(1, 12):
        mid = picture(a[i])
        count = adapter.pair(picture(real[i-1]), picture(real[i]), mid, i-1)
        check(0 <= count <= 72, "tile count")
        check(np.array_equal(mid, a[i] if i <= 3 else b[i]), "unexpected restart output")
        result.append(count)
    return result


def full_pass(root, run, protected, manifest):
    # Historical E909 plain runs, never pooled with the new timing samples.
    prior = []
    for arm, tag in zip("ABBA", "51d524da 17cff6b7 e7eea128 e5e1d25a".split(), strict=True):
        [d] = (root/arm).glob("run-"+tag+"*")
        check((d/"after.txt").is_file(), "unfinished full run")
        files = sums(d/"payload/sums")
        check(files.pop(WORKER) == PINS[arm], "wrong full pass worker")
        current = sums(run/"payload/sums")
        del current[WORKER]
        check(current == files and (d/"driver.txt").read_bytes() == (run/"driver.txt").read_bytes(),
              "unmatched full pass payload")
        t = timing(d, "npu60")
        check(t["real"] == sha(run/"npu60-real.rgba"), "different historical input")
        prior.append((d, t))
    mid = "npu60-mid.rgba"
    base = sha(run/mid)
    check(base == sha(prior[0][0]/mid) == sha(prior[3][0]/mid) and
          sha(prior[1][0]/mid) == sha(prior[2][0]/mid), "different full pass control or repeat")
    for i, j in ((0, 1), (3, 2)):
        verify_runs(SimpleNamespace(a=prior[i][0]/mid, b=prior[j][0]/mid, layout="sequence", kit=root), manifest)
    changed = outside = 0
    for a, b, full in zip(*(read(d/mid, 12) for d in (run, protected, prior[1][0]))):
        mask = np.any(a != b, axis=2)
        changed += int(mask.sum())
        outside += int(np.any(full[mask] != b[mask], axis=1).sum())
    return dict(changed=changed, different=outside, owner_ms=[t["owner_ms"] for _, t in prior])


def probe_model(fixture, manifest):
    # Conditional on continuous fence readiness after eight sources.
    def crop(i):
        src = fixture/"rgss"/f"in_{i:02d}.rgba"
        check(sha(src) == manifest["files"]["rgss/"+src.name], "phase input")
        frame = np.memmap(src, mode="r", dtype="u1", shape=(720, 1280, 4))
        rgb = frame[292:427, 520:760, :3].astype("f")
        return (.299*rgb[..., 0]+.587*rgb[..., 1]+.114*rgb[..., 2]).astype("d")
    frames = [crop(i) for i in range(32)]
    return probe_windows(frames, np.array(manifest["phase"])/16)


def probe_windows(frames, offsets):
    # Original 25dd9dd8 timing harness: 32 warm-up plus 96 measured inputs.
    # With an eight-entry ledger, source 7 is the first eligible observation.
    votes = []
    mad = []
    for start in range(7, 128-5, 5):  # fifth image is consumed on the next submission
        data = np.array([frames[k % 32] for k in range(start, start+5)])
        mad.append(float(np.abs(data[0]-data[4]).mean()))
        if mad[-1] > 1.2:
            continue
        y = data[:, 1:-1, 1:-1]
        gx = (data[0, 1:-1, 2:] - data[0, 1:-1, :-2])/2
        gy = (data[0, 2:, 1:-1] - data[0, :-2, 1:-1])/2
        dt = y[0]-y[1:4]
        mask = ((np.abs(y[4]-y[0]) < 2) & (np.abs(dt).max(axis=0) >= 1) &
                (gx*gx+gy*gy >= 100))
        grad = np.stack([gx[mask], gy[mask]])
        if mask.sum() < 200 or abs(np.linalg.det(grad@grad.T)) < 1e-3:
            continue
        shifts = np.linalg.solve(grad@grad.T, grad@dt[:, mask].T).T
        expected = offsets[np.arange(start+1, start+4) % 4]-offsets[start % 4]
        gain = float(np.sum(shifts*expected)/np.sum(expected**2))
        votes.append(dict(start=start, record=start+5-32, gain=gain, edges=int(mask.sum()),
                          middle=np.abs(data[1:4]-data[0]).mean(axis=(1, 2)).tolist()))
    return dict(mad=mad, votes=votes)


def compare(args, manifest, runs, layout, case):
    mid = case+(".rgba" if layout == "pair" else "-mid.rgba")
    times = [dict(timing(d, case), mid=sha(d/mid)) for d in runs]
    check(times[0]["mid"] == times[3]["mid"] and times[1]["mid"] == times[2]["mid"],
          "midpoint repeat mismatch")
    if layout != "pair":
        check(len({t["real"] for t in times}) == 1, "real outputs differ")
    if case == "npu60m69":
        check(times[0]["mid"] == times[1]["mid"], "bypass changed")
    def pair(i, j):
        return SimpleNamespace(a=runs[i]/mid, b=runs[j]/mid, layout=layout, kit=args.kit,
                               fixture=args.fixture, glyphs=args.glyphs)
    # The second order has identical pixels. Validate both, score once.
    verify_runs(pair(3, 2), manifest)
    quality = score(pair(0, 1))
    rows = quality.pop("rows")
    a, b = [read(d/mid, len(rows)) for d in runs[:2]]
    ref = read(args.fixture/"reference.rgba", 64)
    regions = region_ids(analytic_regions(args.glyphs))
    for i, row in enumerate(rows):
        row["harm"] = harm(a[i], b[i], ref[row["label"]], regions)
    quality["all"] = aggregate(rows)
    quality["per_label"] = [aggregate([row]) for row in rows]
    if layout == "pair":
        quality.update(cold=aggregate(rows[:3]), eligible=aggregate(rows[3:]))
        check(quality["cold"]["changed"] == 0, "edited before four observations")
    if case == "npu60":
        # The triangular trajectory reverses at t=16 (label 32).
        quality.update(forward=aggregate(rows[:5]), reverse=aggregate(rows[5:]))
        if args.full:
            quality["full_pass"] = full_pass(args.full, runs[0], runs[1], manifest)
        if args.scalar:
            real = read(runs[0]/"npu60-real.rgba", 12)
            quality["restart_tiles"] = restart(args.scalar, real, a, b)
            quality.update(warm_edits_lost_on_restart=aggregate(rows[1:4]), after_history=aggregate(rows[4:]))
    if case == "npu60j":
        quality["probe_prediction"] = probe_model(args.fixture, manifest)
    return dict(timing=times, quality=quality)


def analyze(args):
    kit = args.kit/"SHA256SUMS"
    fixture = args.fixture/"manifest.json"
    check(sha(kit) == KIT and sha(fixture) == FIXTURE, "changed kit or fixture")
    pins = sums(kit)
    for name, digest in pins.items():
        check(sha(args.kit/name) == digest, "changed kit file "+name)
    manifest = json.loads(fixture.read_text())
    results = {}
    for family, layout, times, ids, cases in RUNS:
        runs = receipts(args, family, times, ids, cases, pins)
        for case in cases:
            results[case] = compare(args, manifest, runs, layout, case)
    return results


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("kit", "wrappers", "fixture", "glyphs"):
        parser.add_argument(key, type=Path)
    parser.add_argument("--scalar", type=Path, help="also check a fresh history against real endpoints")
    parser.add_argument("--full", type=Path, help="also compare the older E909 full pass")
    print(json.dumps(analyze(parser.parse_args()), indent=2))
