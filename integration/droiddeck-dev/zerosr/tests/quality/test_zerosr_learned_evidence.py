"""Recompute the history filter and delivery results recorded in LEARNED.md."""
import hashlib
import importlib.util
import json
import math
from pathlib import Path
import statistics
import unittest


ROOT = Path(__file__).resolve().parents[2]
DATA = ROOT / "measurements/evidence/temporal"
spec = importlib.util.spec_from_file_location("comparison", ROOT / "spatial/comparison.py")
comparison = importlib.util.module_from_spec(spec)
spec.loader.exec_module(comparison)

OLD = json.loads((DATA / "zero13.json").read_text())
RUN = json.loads((DATA / "learned.json").read_text())
HOST = RUN["host"]
CASES = RUN["device"]["cases"]
CORE = HOST["sets"]["core"]


def hardware(name):
    original = OLD["cases"].get(name, {}).get("results", {})
    return {k: v["scores"]["all"] for k, v in {**original, **CASES[name]["results"]}.items()}


class LearnedEvidence(unittest.TestCase):
    def test_source_identity_and_alignment(self):
        self.assertEqual(hashlib.sha256((DATA / "zero13.json").read_bytes()).hexdigest(),
                         RUN["release_sha256"])
        device = RUN["device"]
        self.assertEqual((device["frames"], device["first"], device["output"]), (24, 14, "1920x1080"))
        self.assertEqual(device["profiles"], {"raw": [10, 0], "rgss": [20, 20]})
        self.assertEqual(device["fields"], [*comparison.FIELDS, "flick"])
        self.assertEqual(device["driver"], OLD["turnip"])
        for name in ("tag", "libvulkan.so"):
            self.assertEqual(device["binaries"][name], OLD["binaries"][name])
        self.assertEqual(device["binaries"]["released"], OLD["release"]["models"]["lib/arm64-v8a/libzerosr.so"])
        self.assertEqual(len(CASES), 16)
        for name, entry in CASES.items():
            with self.subTest(size=name):
                raw = CASES[name.split("-")[0] + "-raw"]
                self.assertEqual(raw["seed"], entry["seed"])
                for target in ("truth.rgba", "flow.bin", "id.bin"):
                    self.assertEqual(raw["sha256"][target], entry["sha256"][target])
                self.assertEqual(raw["sha256"]["in.rgba"] != entry["sha256"]["in.rgba"], name.endswith("-rgss"))
                arms = entry["results"]
                for k, arm in arms.items():
                    self.assertRegex(arm["sha256"], "^[0-9a-f]{64}$")
                    checks = arm["checks"]
                    self.assertEqual((checks["verified"], checks["scored"], checks["gpu_mhz"]), (11, 10, 615))
                    self.assertEqual(checks["offset"], int(k.startswith("npu")))
                    self.assertTrue(all(math.isfinite(x) and x > 0 for x in arm["scores"]["all"]))
                for control in entry.get("control", {}).values():
                    self.assertEqual(control["sha256"], arms["npu"]["sha256"])
                if name in OLD["cases"]:
                    old = OLD["cases"][name]
                    self.assertEqual(entry["sha256"], old["sha256"])
                    if name.endswith("-raw"):
                        for arm, ref in (("gpu", "gpu"), ("npu", "npu"), ("full0", "full"), ("npu13_0", "npu13")):
                            self.assertEqual(arms[arm]["sha256"], old["results"][ref]["sha256"])

    def test_same_processor_on_thor(self):
        for mode, arm, ref, delta in (
                ("raw", "gpu", "full", [-2.691, -1.072, .690]),
                ("raw", "npu", "npu13", [-7.169, -7.121, .440]),
                ("raw", "gpu0", "full0", [-2.880, -1.718, -.377]),
                ("raw", "gpu20", "full", [-2.358, -.327, 1.790]),
                ("raw", "npu20", "npu13", [-6.523, -5.467, 3.207]),
                ("rgss", "gpu", "lite", [-3.577, -7.667, 1.643]),
                ("rgss", "gpu", "full", [-2.919, -6.932, 1.473]),
                ("rgss", "npu", "npu13", [-6.299, -11.792, 1.927])):
            rows = [hardware(k) for k in OLD["cases"] if k.endswith("-" + mode)]
            self.assertEqual(len(rows), 3)
            self.assertEqual(comparison.compare(rows, arm, ref)["delta"], delta)
        for h, w in ((540, 960), (720, 1280)):
            for mode in ("raw", "rgss"):
                left, center, right = [hardware(f"{x}x{h}-{mode}") for x in (w - 1, w, w + 1)]
                for k in ("gpu", "npu", "full", "npu13"):
                    change = (left[k][0] + right[k][0]) / (2 * center[k][0]) - 1
                    if k in ("gpu", "npu"):
                        self.assertLess(abs(change), .005 if mode == "raw" else .013)
                    elif h == 720:
                        self.assertGreater(change, .04)

    def test_deadlines_separate_returned_and_applied(self):
        for name, case in CASES.items():
            if "pace" not in case:
                continue
            self.assertEqual(case["pace"].keys(), {"60", "120"})
            for fps, arms in case["pace"].items():
                for k, row in arms.items():
                    early = k in ("copy", "npu")
                    self.assertEqual("early" in row, early)
                    if early:
                        self.assertEqual(row["signals"], row["verified"])
                        self.assertLessEqual(row["early"], row["signals"])
                    self.assertEqual(row["gpu_mhz"], 615)
                    self.assertEqual(row["offset"], int(k != "gpu"))
                    misses = row["misses"]
                    self.assertEqual(sorted(set(misses)), misses)
                    self.assertTrue(all(row["warmup"] <= i < row["warmup"] + row["verified"] for i in misses))
                    self.assertEqual(len(misses) + row["matched"], row["verified"])
                    if fps == "60" or k == "gpu":
                        self.assertEqual(misses, [])
        for mode, size, expected in (
                ("raw", "1280x720", [478, 480]), ("rgss", "1280x720", [478, 480]),
                ("raw", "1918x1078", [465, 428, 478]), ("rgss", "1918x1078", [35, 224, 475])):
            results = CASES[size + "-" + mode]["pace"]["120"]
            self.assertEqual([results[k]["matched"] for k in ("base", "copy", "npu") if k in results], expected)
            for k in results:
                self.assertEqual((results[k]["warmup"], results[k]["verified"]), (120, 480))
        nearly = CASES["1918x1078-rgss"]["pace"]["120"]
        self.assertEqual(nearly["base"]["completed"], 479)
        self.assertEqual((nearly["npu"]["completed"], nearly["npu"]["early"]), (480, 477))

    def test_crossed_replays(self):
        self.assertEqual({k: len(v) for k, v in HOST["sets"].items()}, {"core": 24, "near": 12, "slow": 6, "test": 16})
        self.assertEqual(HOST["fields"], comparison.FIELDS)
        for group in HOST["sets"].values():
            for case in group:
                self.assertEqual(case["verified"], case["frames"] - 13)
                self.assertNotEqual(case["input_sha256"]["raw"], case["input_sha256"]["rgss"])
        for row in CORE:
            baseline = OLD["replay"]["values"][row["scene"]]
            for mode in ("raw", "rgss"):
                for arm, value in baseline[row["size"] + "-" + mode].items():
                    key = "earlier_" + arm if mode == "rgss" and arm in ("gpu", "npu") else arm
                    self.assertEqual(row[mode][key], value)
        for lane, earlier, against_full, solo, disabled in (
                ("gpu", [-1.072, -6.198, .051], [-2.756, -7.235, 1.749], [-1.001, -6.410, -2.028],
                 [-3.707, -1.730, 5.380]),
                ("npu", [-1.082, -6.814, -.717], [-5.037, -10.023, 2.300], [-.088, -5.070, -1.282],
                 [-5.968, -4.671, 5.931])):
            rows = [row["rgss"] for row in CORE]
            improved = comparison.compare(rows, lane, "earlier_" + lane)
            self.assertEqual((improved["delta"], improved["lower_motion"]), (earlier, 24))
            self.assertEqual(comparison.compare(rows, lane, "full")["delta"], against_full)
            self.assertEqual(comparison.compare(rows, lane, "disabled")["delta"], disabled)
            paired = [{m: v[m][lane] for m in ("raw", "rgss")} for v in CORE]
            self.assertEqual(comparison.compare(paired, "rgss", "raw")["delta"], solo)
        motion = HOST["motion"]
        self.assertEqual(motion["sha256"]["chain"], HOST["binaries"]["final"])
        self.assertEqual(motion["fps"].keys(), motion["seeds"].keys())
        rows = [row for seq in motion["values"].values() for row in seq.values()]
        self.assertEqual(len(rows), 16)
        self.assertEqual(comparison.compare(rows, "gpu", "full")["delta"], [-2.471, -3.372, 4.030])
        self.assertEqual(comparison.compare(rows, "npu", "full")["delta"], [-4.875, -6.933, 4.633])

    def test_archive(self):
        clips = list(RUN["resampled"].values())
        self.assertEqual(sorted(r["frames"] for r in clips), [40] * 5 + [64] * 3)
        self.assertEqual(RUN["archive_fields"], ["luma_rms", "change_rms", "detail"])
        for lane, deltas, loss in (
                ("gpu", [5.234, 13.518, 2.747], [12.277, 4.448]),
                ("npu", [6.327, 14.599, 3.868], [10.949, 3.651])):
            pairs = [{m: v[m][lane] for m in ("raw", "rgss")} for v in clips]
            measured = comparison.compare(pairs, "rgss", "raw")
            self.assertEqual((measured["delta"], measured["lower_error"]), (deltas, 2))
            self.assertEqual([round(statistics.mean(v["loss"][k][0] for v in clips), 3)
                              for k in ("earlier_" + lane, lane)], loss)
        bursts = list(RUN["bursts"].values())
        self.assertEqual(len(bursts), 6)
        for lane, mean, jumps in (("full", .9198, 1.3952), ("gpu", .5368, 1.1291), ("npu", .5432, 1.1652)):
            aircraft = [r[lane]["marked"] for r in bursts if r[lane]["marked"][0] is not None]
            self.assertEqual(len(aircraft), 5)
            self.assertEqual([round(statistics.mean(x), 4) for x in list(zip(*aircraft))[:2]], [mean, jumps])
        for clip, better in (("jet", True), ("forest", True), ("skyrim", False), ("town", False)):
            arms = RUN["loop"][clip]
            for lane in ("gpu", "npu"):
                self.assertEqual(arms[lane][5] < arms["full"][5], better)

    def test_slips(self):
        for name, arm in RUN["slips"].items():
            counts = [v for k, v in arm.items() if k not in {"VOTES", "TOTAL"}]
            self.assertEqual(len(counts), 39)
            self.assertEqual(arm["VOTES"], [1749, 1320, 1320, 1320])
            self.assertEqual(list(map(sum, zip(*counts))), arm["TOTAL"])
            self.assertEqual(arm["TOTAL"], [14, 56, 40, 61] if name == "gpu" else [14, 52, 51, 57])
