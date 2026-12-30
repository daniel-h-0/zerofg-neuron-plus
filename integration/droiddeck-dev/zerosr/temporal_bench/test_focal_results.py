"""Check the matched display, phase and recovery evidence."""

import copy
import json
import sys
import unittest
from pathlib import Path
from unittest.mock import patch

try:
    import numpy as np
except ImportError:
    np = None

HERE = Path(__file__).resolve().parent
if np is not None:
    with patch.object(sys, "path", [str(HERE), *sys.path]):
        import focal_results as f


@unittest.skipIf(np is None, "requires NumPy")
class FocalEvidence(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.raw = json.loads(f.RECORD.read_bytes())
        cls.data = f.verify(cls.raw)

    def test_control_and_target_mismatch_rejected(self):
        for group, path, value in [
            ("wide", ("truth",), "0" * 64),
            ("wide", ("results", "focal_worker", "phase"), "1" * 25),
            ("wide", ("results", "focal_gpu", "metrics", 5, 0), 0),
            ("ratios", ("inputs", "replies"), "1" * 64),
            ("fresh", ("offset", 31), 1),
            ("more", ("results", "focal_worker", "wrong"), [0]),
        ]:
            obj = copy.deepcopy(self.raw)
            target = obj[group][0]
            for k in path[:-1]:
                target = target[k]
            target[path[-1]] = value
            with self.subTest(group=group, path=path), self.assertRaises(ValueError):
                f.verify(obj)
        obj = copy.deepcopy(self.raw)
        obj["wide"][1] = obj["wide"][0]
        with self.assertRaises(ValueError):
            f.verify(obj)

    def test_both_footprints_and_vertical_motion(self):
        for foot in (False, True):
            rows = [r for r in self.data["wide"] if r["case"][1] == foot]
            self.assertEqual(len(rows), 9)
            for key, old in zip(f.BOTH, f.crest.BOTH, strict=True):
                self.assertTrue(
                    np.all(
                        f.glide.pool(rows, key, "wide")
                        < f.glide.pool(rows, old, "wide")
                    )
                )
                if not foot:
                    original = [r for r in rows if r["case"][0] < 6]
                    self.assertGreater(
                        f.crest.contrast(original, key), f.crest.contrast(original, old)
                    )
                    vertical = [r for r in rows if r["step"] == [0, 0.5]]
                    self.assertEqual(len(vertical), 1)
                    cycle = f.glide.pool(vertical, key, "wide")[2]
                    for ref in (old, key.replace("focal", "glide")):
                        self.assertLess(cycle, f.glide.pool(vertical, ref, "wide")[2])

    def test_history_is_unchanged_for_all_scales(self):
        self.assertEqual(len(self.data["ratios"]), 108)
        for r in self.data["ratios"]:
            for key, old in zip(f.BOTH, f.crest.BOTH, strict=True):
                a, b = r["results"][key], r["results"][old]
                self.assertEqual(a["history"], b["history"])
                if r["info"]["size"][0] in (128, 192, 288, 320):
                    self.assertEqual(a["picture"], b["picture"])

    def test_recovery_preserves_the_remaining_misses(self):
        rows = self.data["pilot"] + self.data["more"]
        for group, counts in (
            (rows, (168, 132)),
            ([r for r in rows if r["event"] == "rapid"], (44, 17)),
            (self.data["fresh"], (82, 75)),
            ([r for r in self.data["fresh"] if r["event"] == "split"], (37, 40)),
        ):
            self.assertEqual(
                tuple(f.recovery(group, k)[1] for k in f.RECOVERY[1:]), counts
            )
        self.assertEqual(tuple(f.recovery(rows, k)[5] for k in f.RECOVERY[1:]), (9, 10))
        for row in self.data["orders"]:
            self.assertEqual(
                row["results"]["crest_worker"]["wrong"],
                row["results"]["focal_worker"]["wrong"],
            )
