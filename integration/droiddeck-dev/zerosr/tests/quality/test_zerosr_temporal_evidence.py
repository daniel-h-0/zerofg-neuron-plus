"""Recompute the paired comparisons in measurements/ZERO13.md without the device."""
import hashlib
import importlib.util
import json
import math
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[2]
EVIDENCE = ROOT / "measurements/evidence"
spec = importlib.util.spec_from_file_location("comparison", ROOT / "spatial/comparison.py")
comparison = importlib.util.module_from_spec(spec)
spec.loader.exec_module(comparison)


def read(name):
    return json.loads((EVIDENCE / (name + ".json")).read_text())


REPORT = read("temporal/zero13")


def host(mode):
    return [arms for sizes in REPORT["replay"]["values"].values()
            for key, arms in sizes.items() if key.endswith("-" + mode)]


def device(mode):
    return [{arm: data["scores"]["all"] for arm, data in case["results"].items()}
            for name, case in REPORT["cases"].items() if name.endswith("-" + mode)]


class ReleaseComparison(unittest.TestCase):
    def test_baseline(self):
        record = REPORT["release"]
        self.assertEqual(record["tag"], "dd-zero-13")
        self.assertEqual(record["commit"], "b40c3fca5fca0f050c825afb85631a7cfb92fafd")
        self.assertEqual(len(record["tag_headers"]), 47)
        for key in ("lib/arm64-v8a/libzerosr.so", "assets/zero/workers/sr/ctx/zerosr15_opt3.ctx",
                    "assets/zero/workers/sr/ctx/zerosr20_opt3.ctx"):
            self.assertRegex(record["models"][key], "^[a-f0-9]{64}$")
        self.assertEqual((REPORT["frames"], REPORT["first"], REPORT["output"]), (24, 14, "1920x1080"))
        self.assertEqual(REPORT["fields"], [*comparison.FIELDS, "flick"])
        self.assertEqual([REPORT[k + "_sharp"] for k in ("gpu", "npu", "legacy", "temporal")], [10, 0, 20, 20])

    def test_repeated_release_and_workspace_scores(self):
        for name, expected in REPORT["host"].items():
            self.assertEqual(hashlib.sha256((EVIDENCE / "spatial" / name).read_bytes()).hexdigest(), expected)
        curves, rgss, full = (read("spatial/" + name) for name in ("curves", "accumulator", "full"))
        replay = REPORT["replay"]
        self.assertEqual(replay["fields"], comparison.FIELDS)
        self.assertEqual(replay["seeds"], full["seeds"])
        self.assertEqual(replay["values"].keys(), full["values"].keys())
        self.assertEqual(replay["binaries"]["reference"], curves["sha256"]["reference"])
        for scene, sizes in replay["values"].items():
            self.assertEqual(sizes.keys(), curves["values"][scene].keys() | rgss["values"][scene].keys())
            for key, arms in sizes.items():
                data = rgss if key.endswith("-rgss") else curves
                self.assertEqual(arms["full"], full["values"][scene][key])
                for arm in ("lite", "gpu", "npu"):
                    self.assertEqual(arms[arm], data["values"][scene][key][arm])
        for mode in ("raw", "aa", "rgss"):
            self.assertEqual(len(host(mode)), 24)

    def test_source_and_timing_coverage(self):
        cases = REPORT["cases"]
        self.assertEqual(cases.keys(), {sz + "-" + mode for sz in ("960x540", "1280x720", "1365x767")
                                       for mode in ("raw", "rgss")})
        for name, case in cases.items():
            self.assertEqual(case["seed"], REPORT["replay"]["seeds"][case["scene"]])
            raw = cases[name.split("-")[0] + "-raw"]
            self.assertEqual(raw["seed"], case["seed"])
            for file in ("truth.rgba", "flow.bin", "id.bin"):
                self.assertEqual(raw["sha256"][file], case["sha256"][file])
            temporal = name.endswith("-rgss")
            self.assertEqual(raw["sha256"]["in.rgba"] != case["sha256"]["in.rgba"], temporal)
            self.assertEqual(case["results"].keys(), {"lite", "full", "npu13", "gpu", "npu"})
            for arm, result in case["results"].items():
                scores = result["scores"]["all"]
                self.assertEqual(len(scores), len(REPORT["fields"]))
                self.assertTrue(all(math.isfinite(x) and x > 0 for x in scores))
                self.assertEqual("pace60" in result, temporal)
                for check, scored, verified in [("checks", 10, 11), ("pace60", 120, 120)][:1 + temporal]:
                    data = result[check]
                    self.assertEqual((data["scored"], data["verified"]), (scored, verified))
                    self.assertEqual(data["offset"], int(arm.startswith("npu")))
                    self.assertEqual(data["gpu_mhz"], 615)
                    self.assertGreater(data["gpu_us"], 0)
                    if arm.startswith("npu"):
                        self.assertGreater(data["htp_us"], 0)
                    else:
                        self.assertIsNone(data["htp_us"])

    def test_same_backend_comparisons(self):
        for mode, arm, ref, delta in (
                ("raw", "gpu", "lite", [-3.278, -1.774, 1.137]),
                ("rgss", "gpu", "lite", [-2.022, -0.934, 1.757]),
                ("raw", "gpu", "full", [-2.691, -1.072, 0.69]),
                ("rgss", "gpu", "full", [-1.352, -0.136, 1.587]),
                ("raw", "npu", "npu13", [-7.169, -7.121, 0.44]),
                ("rgss", "npu", "npu13", [-5.009, -4.821, 2.52])):
            self.assertEqual(comparison.compare(device(mode), arm, ref)["delta"], delta)
        for arm in ("gpu0", "npu"):
            result = comparison.compare(host("raw"), arm, "full0")
            self.assertEqual((result["lower_error"], result["lower_motion"]), (24, 24))

    def test_cost_of_enabling_jitter(self):
        pairs = [(arms, sizes[key.replace("-rgss", "-raw")])
                 for sizes in REPORT["replay"]["values"].values()
                 for key, arms in sizes.items() if key.endswith("-rgss")]
        for arm, delta in (("lite", [-1.281, -0.991, -2.123]), ("full", [-1.197, -0.994, -2.316]),
                           ("gpu", [0.08, -0.083, -2.079]), ("npu", [1.019, 2.031, -0.565])):
            rows = [{"on": a[arm], "off": b[arm]} for a, b in pairs]
            self.assertEqual(comparison.compare(rows, "on", "off")["delta"], delta)
