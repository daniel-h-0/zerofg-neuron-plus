"""Keep the recorded-image comparison paired, including phase rejections."""

import contextlib
import importlib.util
import io
import json
import unittest
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
EVIDENCE = ROOT / "measurements/evidence/temporal/recordings-26.json"
SPEC = importlib.util.spec_from_file_location(
    "recording_pairs", ROOT / "temporal_bench/recording_pairs.py"
)
pairs = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(pairs)


class RecordingPairs(unittest.TestCase):
    def setUp(self):
        self.data = json.loads(EVIDENCE.read_text())
        self.sweep = [row for row in self.data["cases"] if row["group"] == "sweep"]
        self.device = [row for row in self.data["cases"] if row["group"] == "device"]
        self.test = self.sweep[0]["rgss"]

    def table(self, group="sweep", control="lab", size=None):
        dest = io.StringIO()
        with contextlib.redirect_stdout(dest):
            pairs.report(self.data, group, control, size)
        return dest.getvalue()

    def test_report(self):
        groups = Counter(row["group"] for row in self.data["cases"])
        self.assertEqual(groups, {"sweep": 96, "neighbors": 48, "device": 8})
        self.assertEqual(len({row["clip"] for row in self.sweep}), 12)
        self.assertEqual(set(Counter(row["size"] for row in self.sweep).values()), {12})
        table = self.table()
        self.assertIn("raw gpu 96/96 -1.38876 +0.90571 +0.85753", table)
        self.assertIn("rgss npu_reference 96/96 -6.74142 -1.78206 -3.32186", table)
        self.assertIn("raw gpu 12/12 +1.14032", self.table(size="640x360"))
        self.assertIn("raw full 12/12 -2.17381", self.table(control="general"))
        self.assertIn("raw gpu 48/48", self.table("neighbors"))

    def test_different_references(self):
        row = self.sweep[0]
        out = self.test["scores"]["gpu"]
        controls = (
            ("lab", self.test["scores"]["full"]),
            ("single", row["raw"]["scores"]["gpu"]),
            ("general", self.test["general"]),
            ("placed", self.test["placed"]["gpu"]),
        )
        self.assertEqual(len({s[-1] for _, s in controls}), len(controls))
        for name, expected in controls:
            result = pairs.comparison(row, "rgss", "gpu", name)
            self.assertAlmostEqual(result[0], 100 * (out[0] / expected[0] - 1))
            self.assertAlmostEqual(result[4], out[4] - expected[4])
            self.assertAlmostEqual(result[5], 100 * (out[5] - expected[5]))
        with self.assertRaises(ValueError):
            self.table("neighbors", "placed")
        with self.assertRaises(ValueError):
            self.table(control="general", size="853x480")

    def test_detected_phase_includes_early_errors_only_with_own_history(self):
        rejected, early = [], []
        for row in self.sweep:
            info = row["rgss"]["detector"]["full"]
            if info["wrong"]:
                change = pairs.comparison(row, "rgss", "gpu", "detected")
                if max(info["wrong"]) >= 13:
                    self.assertIsNone(change)
                    rejected.append(row)
                else:
                    self.assertEqual(
                        change,
                        pairs.delta(row["rgss"]["scores"]["gpu"], info["accepted"]),
                    )
                    early.append(row)
        self.assertEqual((len(rejected), len(early)), (10, 4))
        self.assertIn("rgss gpu 86/96 -6.58938", self.table(control="detected"))
        del early[0]["rgss"]["detector"]["full"]["accepted"]
        with self.assertRaisesRegex(ValueError, "eligibility"):
            pairs.validate(self.data)

    def test_device_baseline_uses_its_own_route_and_excludes_phase_loss(self):
        val = self.device[0]
        raw = val["raw"]["scores"]
        self.assertEqual(
            pairs.comparison(val, "raw", "npu_reference", "lab"),
            pairs.delta(raw["npu_reference"], raw["npu13"]),
        )
        self.assertIn("rgss npu_reference 7/8 -7.49755", self.table("device"))
        lost = next(x["rgss"] for x in self.device if "rejected" in x["rgss"])
        self.assertEqual(lost["rejected"]["full"]["wrong"], [33, 34, 35])
        lost["scores"]["full"] = raw["full"]
        with self.assertRaisesRegex(ValueError, "conflicting"):
            pairs.validate(self.data)

    def test_bad_motion_or_derived_score(self):
        clip = self.data["clips"][self.sweep[0]["clip"]]
        clip["accepted"] = clip["tested"] + 1
        with self.assertRaisesRegex(ValueError, "motion"):
            pairs.validate(self.data)
        clip["accepted"] = clip["tested"]
        self.test["placed"]["gpu"][0] = float("nan")
        with self.assertRaisesRegex(ValueError, "score"):
            pairs.validate(self.data)

    def test_duplicate_source_or_wrong_phase_ledger(self):
        old = self.test["input"]
        self.test["input"] = self.sweep[0]["raw"]["input"]
        with self.assertRaisesRegex(ValueError, "duplicate input"):
            pairs.validate(self.data)
        self.test["input"] = old
        self.test["labels"] = self.sweep[0]["raw"]["labels"]
        with self.assertRaisesRegex(ValueError, "labels|ledger"):
            pairs.validate(self.data)

    def test_missing_placement_or_detector_check(self):
        del self.test["verified"]["npu_reference"]
        with self.assertRaisesRegex(ValueError, "route controls"):
            pairs.validate(self.data)
        del self.test["placed"]
        with self.assertRaisesRegex(ValueError, "four-phase"):
            pairs.validate(self.data)


if __name__ == "__main__":
    unittest.main()
