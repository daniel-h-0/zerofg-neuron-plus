"""Check the archived scheduling experiment, optionally against private replay logs."""
import argparse
from collections import defaultdict
from copy import deepcopy
from hashlib import sha256
import json
from math import ceil, isfinite
from pathlib import Path
import re
from statistics import median
import sys
import unittest

SUITE = Path(__file__).resolve().parents[2] / "suite"
sys.path.insert(0, str(SUITE))
from check_cells import digest, driver, payload, timing
from turnip_metrics import summarize

ARCHIVE = SUITE.parent / "measurements/evidence/turnip/scheduling.json"
REFERENCE = json.loads(ARCHIVE.with_name("symmetric.json").read_text(encoding="utf8"))
SIZES = ("1280x720", "960x540")
PROFILES = ("npu60", "npu60j")
ARMS = ("single", "early")
WARM, MEASURED = 32, 96


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


def quantiles(x):
    return [round(median(x), 4), round(sorted(x)[ceil(len(x) * .95) - 1], 4)]


def check_config(path, early):
    name = path.stem
    expected = [
        "enable=1", "mode=1", "grid=npu", "fg=" + ("off" if name == "srnpu60" else "neuron"),
        "fg_force_mult=2", "neuron_mode=70", "neuron_workers=4", "shm=ledger.bin",
        "autoskip_file=skip.state", "npu_sync=0", "auto_skip_taa=1",
        *(["early_fold=1"] if early else []), f"temporal={int(name.endswith('j'))}", "temporal_detail=0",
    ]
    # Bundles made after the jitter check add verify_jitter=0 to the synthetic phase fixture.
    allowed = [expected] + ([expected + ["verify_jitter=0"]] if name.endswith("j") else [])
    require(path.read_text(encoding="utf8").splitlines() in allowed, "unexpected configuration")


def case(folder, names, size, frames):
    require(driver(folder) == ("1.7.0", REFERENCE["driver_sha256"]), "driver mismatch")
    replay, common, inputs = payload(folder, size, frames, names)
    graph = "zerosr15" if size == "1280x720" else "zerosr20"
    ctx = digest(folder / f"payload/npu_sr/ctx/{graph}_opt3.ctx")
    ref = REFERENCE["runs"][size]
    require(inputs == ref["inputs_32_sha256"] and ctx == ref["symmetric_context_sha256"],
            "input window or HTP context changed")
    return replay, common, inputs, ctx


def measured(path, size, frames):
    stats = summarize(path)
    require(stats["profile"] == path.stem and stats["input_size"] == size and stats["inputs"] == frames
            and stats["used"] == stats.get("frames", stats.get("pairs")) == MEASURED
            and not stats["temporal_detail"] and "sequence" not in stats, "wrong replay or missing correction")
    text = path.read_text(encoding="utf8")
    rows = [list(map(float, s.split(","))) for s in text.splitlines() if re.match(r"^\d+,", s)]
    return stats, text, rows


def integrated(root):
    cases, binaries = {}, set()
    for folder in root.glob("run-*"):
        names = sorted(p.stem for p in folder.glob("*.log"))
        early = names == list(PROFILES)
        require(early or names == [*PROFILES, "srnpu60"], "unexpected profile matrix")
        arm = ARMS[int(early)]
        size = summarize(folder / "npu60.log")["input_size"]
        replay, _, inputs, ctx = case(folder, names, size, 32)
        binaries.add(replay)
        # check_cells.payload verifies all hashes. Exclude the deliberately
        # different configurations only after checking every line separately.
        manifest = (folder / "payload/sums").read_text(encoding="utf8").splitlines()
        require({s.split("  ")[1] for s in manifest if s.endswith(".conf")} == {n + ".conf" for n in names},
                "unexpected config files")
        common = "".join(s + "\n" for s in sorted(manifest) if not s.endswith(".conf"))
        shared = dict(inputs_32_sha256=inputs, context_sha256=ctx,
                      non_config_sha256=sha256(common.encode("ascii")).hexdigest())
        bucket = cases.setdefault(size, dict(payload=shared, profiles={}))
        require(bucket["payload"] == shared, "payload changed between arms")
        for name in names:
            check_config(folder / f"payload/{name}.conf", early)
            path = folder / f"{name}.log"
            stats, text, rows = measured(path, size, 32)
            expected = MEASURED + WARM if early else 0
            require(re.findall(r"^early_fold requested=(\d+) submitted=(\d+)$", text, re.M) ==
                    [(str(int(early)), str(expected))], "wrong split count")
            _, _, images = timing(path, False)
            entry = bucket["profiles"].setdefault(name, dict(sample_15_sha256=images))
            require(entry["sample_15_sha256"] == images and arm not in entry,
                    "retained output differs or duplicate run")
            entry[arm] = dict(corrected=stats["used"], submitted=expected, drains=stats["drains"],
                              skips_with_warmup=stats["skips_with_warmup"],
                              record_ms=quantiles([r[1] for r in rows]),
                              readback_ms=quantiles([r[4] for r in rows]),
                              interval_ms=quantiles([r[10] for r in rows]))
    require(len(binaries) == 1, "integrated replay build changed")
    return dict(replay_sha256=binaries.pop(), windows=cases)


def prototype(single, early):
    groups, builds, manifests = defaultdict(list), {}, {}
    for arm, root in zip(ARMS, (single, early)):
        split = int(arm == "early")
        for folder in root.glob("run-*"):
            first = summarize(folder / "npu60.log")
            if "sequence" in first:
                continue
            size = first["input_size"]
            binary, common, _, _ = case(folder, PROFILES, size, 128)
            require(builds.setdefault(arm, binary) == binary and manifests.setdefault(size, common) == common,
                    "prototype controls changed")
            for name in PROFILES:
                _, text, rows = measured(folder / f"{name}.log", size, 128)
                count = WARM + MEASURED
                marks = re.findall(r"^fold_time,([\d.,]+)$", text, re.M)
                require(len(marks) == count and re.findall(r"^fold_state,arm=(\d+),submissions=(\d+)$",
                        text, re.M) == [(str(split), str(split * count))], "incomplete trace")
                for i, line in enumerate(marks):
                    index, ticket, active, ok, complete, *stages = map(float, line.split(","))
                    require(index == i and active == split and ok == complete == 1 and len(stages) == 5
                            and all(isfinite(t) and t >= 0 for t in stages), "fence or timing failure")
                    if i >= WARM:
                        row = rows[i - WARM]
                        require(row[7] == ticket and stages[-1] > 0, "mismatched or absent generation")
                        groups[size, name, arm].append((row[1] + sum(stages), row[4]))
    windows = {}
    for (size, name, arm), rows in groups.items():
        ready, readback = zip(*rows)
        windows.setdefault(size, {}).setdefault(name, {})[arm] = dict(
            pairs=len(rows), ready_ms=quantiles(ready), readback_ms=quantiles(readback),
            ready_over_period=sum(t > 1000 / 60 for t in ready))
    return dict(replay_sha256=builds, common_sha256=manifests, windows=windows)


def validate(data):
    def digest_field(value):
        require(bool(re.fullmatch(r"[a-f0-9]{64}", value)), "malformed hash")

    def timings(row, *fields):
        for key in fields:
            mid, p95 = row[key]
            require(0 < mid <= p95 < 1000, "invalid timing")

    require(data["schema"] == 1 and data["driver_sha256"] == REFERENCE["driver_sha256"]
            and data["driver"] == REFERENCE["driver"] and data["device"] == REFERENCE["device"]
            and data["output"] == "1920x1080" and data["quantiles"] == ["median", "p95_nearest_rank"]
            and data["warmup"] == WARM and data["measured"] == MEASURED, "unrecognized replay")
    cases, proto = data["integrated"], data["prototype"]
    digest_field(cases["replay_sha256"])
    require(set(cases["windows"]) == set(proto["windows"]) == set(SIZES), "missing input")
    require(len(set(proto["replay_sha256"].values())) == 2, "missing prototype arm")
    for arm in ARMS:
        digest_field(proto["replay_sha256"][arm])
    for size in SIZES:
        entry = cases["windows"][size]
        digests, profiles = entry["payload"], entry["profiles"]
        digest_field(digests["non_config_sha256"])
        digest_field(proto["common_sha256"][size])
        ref = REFERENCE["runs"][size]
        require(digests["context_sha256"] == ref["symmetric_context_sha256"] and
                digests["inputs_32_sha256"] == ref["inputs_32_sha256"], "wrong graph or fixture")
        require(set(profiles) == {*PROFILES, "srnpu60"}, "missing profile")
        for name, item in profiles.items():
            paired = name in PROFILES
            arms = set(ARMS) if paired else {"single"}
            require(set(item) == arms | {"sample_15_sha256"}, "missing or unexpected arm")
            sample = item["sample_15_sha256"]
            require(set(sample) == ({"mid", "real"} if paired else {"real"}), "wrong output roles")
            for value in sample.values():
                digest_field(value)
            for arm in arms:
                r = item[arm]
                require(r["corrected"] == MEASURED and not r["drains"] and
                        r["submitted"] == (WARM + MEASURED if arm == "early" else 0) and
                        0 <= r["skips_with_warmup"] <= WARM, "invalid coverage or split count")
                timings(r, "record_ms", "readback_ms", "interval_ms")
                if paired:
                    trial = proto["windows"][size][name][arm]
                    require(trial["pairs"] == 2 * MEASURED and
                            0 <= trial["ready_over_period"] <= trial["pairs"], "wrong trace size")
                    timings(trial, "ready_ms", "readback_ms")
        require(profiles["srnpu60"]["sample_15_sha256"]["real"] ==
                profiles["npu60"]["sample_15_sha256"]["real"], "spatial samples differ")
    host = data["host"]
    require(set(host["pins"]) == {"c83d4bc", "8283f43"} and host["frames_per_pin"] == 256 and
            host["blocked_resolves"] == 19 and host["split_real_batches"] == 22 and
            host["real_batches"] == 48 and host["aborts"] == 24 and host["settled"] and host["quarantined"],
            "host coverage changed")


class Scheduling(unittest.TestCase):
    def test_documented_numbers(self):
        data = json.loads(ARCHIVE.read_text(encoding="utf8"))
        note = (SUITE.parent / "measurements/SCHEDULING.md").read_text(encoding="utf8")
        late, skipped = dict.fromkeys(ARMS, 0), 0
        for size in SIZES:
            profiles = data["integrated"]["windows"][size]["profiles"]
            stages = data["prototype"]["windows"][size]
            for name, label in zip(PROFILES, ("spatial", "jitter")):
                cells = [size.split("x")[1] + "p " + label]
                for source, field in ((stages, "ready_ms"), (profiles, "readback_ms")):
                    for stat in range(2):
                        cells.append(" → ".join(f"{source[name][a][field][stat]:.2f}" for a in ARMS))
                self.assertIn("| " + " | ".join(cells) + " |", note)
                for arm in ARMS:
                    late[arm] += stages[name][arm]["ready_over_period"]
                    skipped += profiles[name][arm]["skips_with_warmup"]
        self.assertEqual(late, {"single": 5, "early": 0})
        self.assertEqual(skipped, 3)

    def test_archived_evidence(self):
        data = json.loads(ARCHIVE.read_text(encoding="utf8"))
        validate(data)
        for key, value in (("submitted", 127), ("corrected", 95), ("drains", 1), ("record_ms", [2, 1])):
            bad = deepcopy(data)
            bad["integrated"]["windows"]["1280x720"]["profiles"]["npu60"]["early"][key] = value
            with self.subTest(key=key), self.assertRaises(ValueError):
                validate(bad)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--replay", type=Path, help="integrated replay directory containing four saved runs")
    parser.add_argument("--traces", type=Path, nargs=2, metavar=("SINGLE", "EARLY"),
                        help="optional directories containing instrumented prototype runs")
    args = parser.parse_args()
    saved = json.loads(ARCHIVE.read_text(encoding="utf8"))
    if args.replay:
        require(integrated(args.replay) == saved["integrated"], "integrated measurements differ")
    if args.traces:
        require(prototype(*args.traces) == saved["prototype"], "prototype measurements differ")
    unittest.main(argv=[sys.argv[0]])
