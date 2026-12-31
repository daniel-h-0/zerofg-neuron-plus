"""Keep the sharp, smooth and recovery comparisons paired and reproducible."""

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
        import lark_results as trial


@unittest.skipIf(np is None, "requires NumPy")
class LarkResults(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.raw = trial.read(trial.RECORD)
        cls.data = trial.verify(cls.raw)

    def test_detail(self):
        a = trial.audit
        for old, control, new in zip(
            trial.prior.BOTH, trial.SMOOTH, trial.BOTH, strict=True
        ):
            for r in trial.directions(self.data) + self.data["sizes"]:
                errors = a.glide.pool([r], new, "wide")
                self.assertTrue(np.all(errors < a.glide.pool([r], old, "wide")))
                if not r["case"][1]:
                    self.assertLess(
                        a.crest.contrast([r], old), a.crest.contrast([r], new)
                    )
                    # The Balanced comparison for neighboring dimensions
                    # has a separate release blocker on the reverse 702p pan.
                    if "size" not in r:
                        for arm in ("full", old.replace("wren", "balanced")):
                            self.assertTrue(
                                np.all(errors < a.glide.pool([r], arm, "wide"))
                            )
            for r in self.raw["grain"]:
                self.assertEqual(r["count"], 6086355)
                self.assertLess(r["rms"][new], r["rms"][control])
                self.assertLess(r["rms"][control], r["rms"][old])
            for group, rows in a.pans(self.data, False):
                if group in ("original", "all"):
                    self.assertTrue(
                        np.all(
                            a.glide.pool(rows, new, "wide")
                            < a.glide.pool(rows, old, "wide")
                        )
                    )
                    self.assertLess(
                        a.crest.contrast(rows, old), a.crest.contrast(rows, new)
                    )

    def test_adjacent_resolution(self):
        # Keep the remaining failure visible. Bound it against Balanced
        # on each metric as well as requiring improvement over Wren.
        for row in self.data["sizes"]:
            for new in trial.BOTH:
                pool = trial.audit.glide.pool
                ratio = pool([row], new, "wide") / pool(
                    [row], new.replace("lark", "balanced"), "wide"
                )
                if row["size"] == [1248, 702] and row["step"][0] < 0:
                    self.assertTrue(np.all(ratio < [1.058, 1.037, 1.040, 1.027]))
                else:
                    self.assertTrue(np.all(ratio < 1))

    def test_motion_by_clip(self):
        # A good aggregate should not hide a loss on one of the original
        # pans, the vertical half-step or the steeper diagonals.
        for group in trial.PANELS:
            for row in self.data[group]:
                for old, new in zip(trial.prior.BOTH, trial.BOTH, strict=True):
                    pool = trial.audit.glide.pool
                    with self.subTest(group=group, step=row["step"], route=new):
                        self.assertTrue(
                            np.all(pool([row], new, "wide") <= pool([row], old, "wide"))
                        )
                        self.assertEqual(
                            row["results"][new]["phase"], row["results"][old]["phase"]
                        )

    def test_period_three(self):
        y = np.zeros((1, 1, 18, 18))
        # Constant luminance errors cancel. A coherent grid survives.
        metric = trial.wren_grain.grid_error
        self.assertEqual(metric(y + 4, y), (1, [0.0, 0.0]))
        grid = y.copy()
        grid[..., ::3, ::3] = 9
        n, scores = metric(grid, y)
        self.assertEqual(n, 1)
        np.testing.assert_allclose(scores, np.sqrt(8.0))
        with self.assertRaises(ValueError):
            metric(y, grid)
        for record in self.raw["grain"]:
            self.assertEqual(record["tiles"], 1929)
            for old, new in zip(trial.prior.BOTH, trial.BOTH, strict=True):
                self.assertLess(record["grid"][new][0], record["grid"][old][0])

    def test_smooth_supplement(self):
        total = 0
        for g in trial.SUPPLEMENT:
            for r in self.data[g]:
                for arm, old in zip(trial.SMOOTH, trial.prior.BOTH, strict=True):
                    if arm in r["results"]:
                        self.assertEqual(r["results"][arm], r["results"][old])
                        total += 1
        self.assertEqual(total, 2676 + 216 + 36 + 48 + 16)

    def test_patch_reuse(self):
        self.assertEqual(trial.tile_overlap(self.data), (384, 0, 0, 384))

    def test_recovery_by_frame(self):
        # Count individual arrivals so fixing a long tail elsewhere
        # cannot pay for a new wrong phase on another clip.
        removed = []
        for g in (*trial.REPEAT, *trial.fresh.BANKS):
            for i, r in enumerate(self.data[g]):
                a, b = (set(r["results"][k]["wrong"]) for k in trial.WORKERS)
                self.assertFalse(b - a, (g, i, b - a))
                if a != b:
                    removed.append((g, i))
        self.assertCountEqual(
            removed,
            [
                ("fresh", 11),
                ("fresh", 23),
                ("drift", 18),
                ("passage", 101),
                ("two", 42),
                ("three", 43),
            ],
        )

    def test_loss_cases(self):
        for group, i, miss in (
            ("two", 42, []),
            ("two", 43, []),
            ("three", 42, []),
            ("three", 43, []),
            ("fresh", 7, [23, 25, 28]),
            ("fresh", 11, [20, 21]),
            ("fresh", 23, [25]),
            ("drift", 18, []),
            ("held", 30, [23]),
            ("advance", 59, [20, 21]),
            ("channel", 55, []),
            ("rotate", 75, []),
            ("rotate", 91, []),
            ("passage", 59, []),
            ("sound", 35, []),
            ("sound", 31, []),
            ("passage", 101, []),
            ("channel", 93, []),
        ):
            self.assertEqual(
                self.data[group][i]["results"]["lark_worker"]["wrong"], miss
            )
        for g, first, correct in (("doublet", 15, 226), ("triplet", 8, 205)):
            cases = self.data[g]
            self.assertEqual(
                trial.compare.paired_counts(cases, trial.WORKERS),
                (31, [first] * 2, 276, [correct] * 2),
            )
            for row in cases:
                self.assertEqual(
                    row["results"]["wren_worker"], row["results"]["lark_worker"]
                )

    def test_counter_checks(self):
        check = trial.lark_cost.check
        work = self.raw["work"]
        self.assertEqual(
            check(work, self.data),
            {"wren_worker": [4000, 153600, 175], "lark_worker": [4000, 87416, 153]},
        )
        bad = copy.deepcopy(work)
        bad[0][3]["lark_worker"][0][1] = 41
        with self.assertRaises(ValueError):
            check(bad, self.data)
        with self.assertRaises(ValueError):
            check(work[:-1], self.data)
        bad = copy.deepcopy(work)
        bad[0][2]["results"]["lark_worker"]["picture"] = "0" * 64
        with self.assertRaises(ValueError):
            check(bad, self.data)
        compiler = self.raw["compiler"]
        self.assertEqual(compiler["phase"]["Instruction Count"], 5111)
        for m in compiler.values():
            self.assertEqual(m["STP Count"] + m["LDP Count"], 0)

    def test_reject_crossed_inputs(self):
        obj = {g: copy.deepcopy(self.raw[g]) for g in trial.fresh.BANKS}
        obj["triplet"][0]["offset"] = obj["doublet"][0]["offset"]
        with self.assertRaises(ValueError):
            trial.check_fresh(obj, {})
        scores = copy.deepcopy(self.raw["grain"])
        scores[0]["rms"]["lark_gpu"] = float("nan")
        with self.assertRaises(ValueError):
            trial.check_grain(scores, trial.read(trial.prior.RECORD), self.data)
