"""Lock the matched Wren comparison, including recovery exceptions."""

import copy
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
        import wren_results as trial


@unittest.skipIf(np is None, "requires NumPy")
class WrenResults(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.raw = trial.read(trial.RECORD)
        cls.data = trial.verify(cls.raw)

    def test_signed_detail(self):
        a = trial.audit
        for old, new in zip(trial.prior.BOTH, trial.BOTH, strict=True):
            suffix = new.split("_")[1]
            for r, grain in zip(
                trial.directions(self.data), self.raw["smooth"]["grain"], strict=True
            ):
                for arm in (new, "smooth_" + suffix):
                    for baseline in (
                        (old, "full", "balanced_" + suffix)
                        if not r["case"][1]
                        else (old,)
                    ):
                        self.assertTrue(
                            np.all(
                                a.glide.pool([r], arm, "wide")
                                < a.glide.pool([r], baseline, "wide")
                            )
                        )
                    if not r["case"][1]:
                        self.assertLess(
                            a.crest.contrast([r], old), a.crest.contrast([r], arm)
                        )
                        self.assertLess(
                            a.crest.contrast([r], arm),
                            a.crest.contrast([r], "balanced_" + suffix),
                        )
                self.assertEqual(grain["count"], 6086355)
                self.assertLess(grain["rms"]["smooth_" + suffix], grain["rms"][old])
            for name, rows in a.pans(self.data, False):
                if name in ("all", "original"):
                    self.assertTrue(
                        np.all(
                            a.glide.pool(rows, new, "wide")
                            < a.glide.pool(rows, old, "wide")
                        )
                    )
                    self.assertGreater(
                        a.crest.contrast(rows, new), a.crest.contrast(rows, old)
                    )
            for group in ("orders", "reverse", "ratios", "spacing"):
                for row in self.data[group]:
                    if new in row["results"]:
                        self.assertEqual(row["results"][old], row["results"][new])
            horizontal = self.data["wide"][2]["results"]
            self.assertEqual(horizontal["cove_" + suffix], horizontal[new])

    def test_recovery(self):
        for group, i, miss in (
            ("held", 30, [23]),
            ("advance", 59, [20, 21]),
            ("channel", 55, []),
            ("drift", 18, [22, 23, 24]),
            ("fresh", 11, [20, 21, 24, 25, 26, 27, 28]),
        ):
            self.assertEqual(
                self.data[group][i]["results"]["wren_worker"]["wrong"], miss
            )
        triples = [
            r
            for g in trial.prior.BANKS
            for r in self.data[g]
            if r["event"] in ("triple", "triple-speed")
        ]
        self.assertEqual(
            trial.prior.paired_counts(triples, trial.WORKERS),
            (188, [51, 60], 1539, [1153, 1187]),
        )
        for offset in (0, 1):
            a, b = [trial.audit.recovery(triples[offset::2], k) for k in trial.WORKERS]
            self.assertLess(b[1], a[1])
            self.assertLess(b[4], a[4])

    def test_new_controls(self):
        cases = trial.fresh
        excluded = set(cases.skip.tile_order()[210:420].ravel())
        used = set()
        for i in range(0, cases.COUNT, 2):
            for g, n in (("three", 3), ("two", 2)):
                _, (scene, offset, at, path) = cases.schedule(g, i)
                _, (other, clock, start, speed) = cases.schedule(g, i + 1)
                self.assertEqual((scene, at), (other, start))
                self.assertEqual(clock, list(range(32)))
                self.assertEqual(offset, [j + n * (j >= at) for j in clock])
                np.testing.assert_array_equal(path, speed)
                self.assertTrue(excluded.isdisjoint(scene["ids"]))
                if g == "three":
                    self.assertTrue(used.isdisjoint(scene["ids"]))
                    used.update(scene["ids"])
        self.assertEqual(len(used), 384)

    def test_reject_contamination(self):
        bad = copy.deepcopy(self.raw)
        bad["smooth"]["grain"][0]["rms"]["smooth_gpu"] = float("nan")
        with self.assertRaises(ValueError):
            trial.verify(bad)
