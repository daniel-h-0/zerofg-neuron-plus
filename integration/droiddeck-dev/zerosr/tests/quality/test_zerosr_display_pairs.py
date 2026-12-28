"""Every display slider position refers to the same unsharpened history."""

import copy
import json
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "temporal_bench"))
try:
    import display_pairs as bench
finally:
    sys.path.pop(0)


class DisplayLevels(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        folder = ROOT / "measurements/evidence/temporal"
        cls.data = json.loads((folder / "display-26.json").read_bytes())
        cls.refs = bench.references(folder)
        cls.records = list(bench.check(cls.data, *cls.refs))

    def test_complete_groups(self):
        for group in bench.GROUPS:
            for route in bench.ROUTES:
                for level in bench.LEVELS:
                    deltas, wins = bench.compare(self.records, group, route, level)
                    self.assertEqual(len(deltas), 7)
                    self.assertEqual(len(wins), 2)
        core, lower = bench.compare(self.records, "core", "gpu", "0")
        self.assertEqual(
            [round(x, 3) for x in core[:4]], [-0.103, -0.164, -0.217, -0.158]
        )
        self.assertEqual(lower, [18, 23])
        games, lower = bench.compare(self.records, "640x360", "npu_reference", "40")
        self.assertEqual([round(x, 3) for x in games[:4]], [0.101, 0.667, 0.553, 0.296])
        self.assertEqual(lower, [4, 0])

    def test_broken_controls_rejected(self):
        for defect in ("clip", "missing", "source", "level", "video"):
            with self.subTest(defect=defect), self.assertRaises(ValueError):
                bad = copy.deepcopy(self.data)
                case = bad["cases"][0]
                if defect == "clip":
                    case["control"] = bad["cases"][1]["control"]
                if defect == "missing":
                    bad["cases"].pop()
                if defect == "source":
                    bad["control"]["files"]["sources"] = "0" * 64
                if defect == "level":
                    case["tests"].pop("10")
                if defect == "video":
                    case["tests"]["0"][2] = float("inf")
                list(bench.check(bad, *self.refs))
