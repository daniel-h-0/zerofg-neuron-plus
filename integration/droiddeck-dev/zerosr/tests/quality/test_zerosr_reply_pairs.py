"""Registered simulated NPU schedules keep the same frames, controls and phases."""

import copy
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "temporal_bench"))
try:
    import reply_pairs as bench
finally:
    sys.path.pop(0)


class MatchedReplies(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.data, cls.sources = bench.load(
            ROOT / "measurements/evidence/temporal/replies-26.json"
        )

    def compare(self, name, group="direct", mode="raw", against="gpu"):
        return bench.compare(self.data, self.sources, group, mode, name, against)

    def test_all_schedules_are_paired(self):
        for group in bench.GROUPS:
            for mode in bench.MODES:
                for name in bench.ORDER:
                    row = self.compare(name, group, mode, "all")
                    self.assertEqual((row["pairs"], row["total"]), (24, 564))
                    if name == "all":
                        self.assertEqual(row["delta"], [0, 0])
                        self.assertEqual(row["hits"], 564)
                        self.assertEqual(row["switches"], 0)
                    if name == "once":
                        self.assertEqual(row["hits"], 540)
                        self.assertEqual(row["switches"], 47)

    def test_same_number_of_spatial_hits_different_error(self):
        rows = [self.compare(k) for k in ("half", "irregular", "burst")]
        self.assertEqual([r["hits"] for r in rows], [282] * 3)
        self.assertEqual([r["switches"] for r in rows], [564, 295, 96])
        self.assertEqual([round(r["delta"][1], 2) for r in rows], [9.79, 5.23, 2.15])
        self.assertEqual(self.compare("all")["lower"], [24, 24])
        self.assertEqual(self.compare("once", mode="rgss")["lower"], [23, 24])

    def test_incomplete_or_wrong_sweep_rejected(self):
        for key in ("lock", "missing", "control", "scores", "order", "pattern"):
            with self.subTest(key=key), self.assertRaises(ValueError):
                changed = copy.deepcopy(self.data)
                case = changed["cases"][0]
                test = case["tests"]["rgss"]
                if key == "lock":
                    test["locked"] -= 1
                elif key == "missing":
                    del test["results"]["half"]
                elif key == "control":
                    test["results"]["all"][-1] = "0" * 64
                elif key == "scores":
                    test["results"]["once"][1] = float("nan")
                elif key == "order":
                    case["index"] = 1
                else:
                    changed["masks"] = "0" * 64
                bench.check(changed, self.sources)
