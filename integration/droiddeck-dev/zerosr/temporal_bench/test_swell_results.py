"""Keep the reversal, secondary controls and the remaining rapid misses visible."""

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
        import swell_results as trial


@unittest.skipIf(np is None, "requires NumPy")
class SwellResults(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.raw = trial.read(trial.RECORD)
        cls.data = trial.verify(cls.raw)

    def test_detail_and_motion(self):
        a = trial.audit
        for old, new, balanced in zip(
            trial.prior.BOTH, trial.BOTH, trial.prior.ORIGINAL[:2], strict=True
        ):
            for row in trial.directions(self.data):
                results = row["results"]
                if row["case"][1]:
                    self.assertEqual(results[old], results[new])
                    continue
                self.assertEqual(results[old]["phase"], results[new]["phase"])
                for ref in (old, balanced, "full"):
                    self.assertTrue(
                        np.all(
                            a.glide.pool([row], new, "wide")
                            < a.glide.pool([row], ref, "wide")
                        )
                    )
                values = [
                    a.crest.contrast([row], k) for k in (old, new, balanced, "full")
                ]
                self.assertLess(max(values[0], values[3]), values[1])
                self.assertLess(values[1], values[2])
            for row in self.data["wide"]:
                if row["case"] != [4, False]:
                    self.assertEqual(row["results"][new], row["results"][old])
            for group in ("spacing", "reverse", "ratios", "orders"):
                for r in self.data[group]:
                    if new in r["results"]:
                        self.assertEqual(r["results"][new], r["results"][old])

    def test_diagonal_controls(self):
        audit = trial.audit
        for old, new in zip(trial.prior.BOTH, trial.BOTH, strict=True):
            for i, row in enumerate(self.data["diagonal"]):

                def errors(k, row=row):
                    return audit.glide.pool([row], k, "wide")

                if i == 0:
                    self.assertEqual(row["results"][old], row["results"][new])
                    continue
                self.assertTrue(np.all(errors(new) < errors(old)))
                detail = audit.crest.contrast([row], new) / audit.crest.contrast(
                    [row], old
                )
                if i == 1:
                    self.assertTrue(0.996 < detail < 1.0)
                else:
                    self.assertGreater(detail, 1.0)
                if i == 3 and new == "swell_worker":
                    self.assertLess(errors(new)[2], errors("coast_worker")[2])

    def test_rapid_and_releases(self):
        a = trial.audit
        changes = set()
        for group in (
            *trial.EVENTS,
            trial.NEW,
            trial.CROSS,
            trial.HOLDOUT,
            trial.REPEAT,
            trial.FINAL,
            trial.CHALLENGE,
        ):
            for i, row in enumerate(self.data[group]):
                old, new = (row["results"][k] for k in trial.WORKERS)
                if old != new:
                    changes.add((group, i))
                    self.assertLess(set(new["wrong"]), set(old["wrong"]))
                    self.assertLess(np.mean(new["ms"]), np.mean(old["ms"]))
        self.assertEqual(changes, {("skip", 17), ("rapid", 21), ("paired", 32)})
        legacy = [r for g in trial.prior.EVENTS for r in self.data[g]]
        self.assertEqual(len(legacy), 552)
        for rows, expected in (
            (legacy, (364, 362)),
            (self.data["rapid"], (56, 50)),
            (self.data[trial.NEW], (49, 49)),
            (self.data[trial.CROSS][::2], (168, 165)),
            (self.data[trial.CROSS][1::2], (261, 261)),
            (self.data[trial.CHALLENGE][::2], (125, 125)),
            (self.data[trial.CHALLENGE][1::2], (248, 248)),
        ):
            self.assertEqual(
                tuple(a.recovery(rows, k)[1] for k in trial.WORKERS), expected
            )

    def test_rejected_override(self):
        disputed = self.raw["disputed"]
        for group, i, expected in (
            ("held", 164, [26, 27]),
            ("confirm", 70, [24]),
            ("confirm", 164, [26, 27]),
        ):
            self.assertEqual(disputed[group][i]["result"]["wrong"], expected)
            row = self.data[group][i]["results"]
            self.assertEqual(row["swell_worker"], row["tide_worker"])
        no_triple = self.raw["double_only"]["final"][99]["result"]
        self.assertEqual(no_triple["wrong"], list(range(23, 30)))
        accepted = self.data[trial.FINAL][99]["results"]
        self.assertEqual(accepted["swell_worker"], accepted["tide_worker"])
        self.assertEqual(accepted["swell_worker"]["wrong"], [28, 29])
        invalid = copy.deepcopy(disputed)
        invalid["held"][1]["input"] = invalid["held"][0]["input"]
        with self.assertRaises(ValueError):
            trial.verify_pilot(
                invalid,
                self.data,
                self.raw["compiler"]["phase"]["frag"],
                ("rapid", "unseen", "paired", "held", "confirm"),
            )

    def test_identity_and_corruption(self):
        pins = trial.swell.profile()
        for stage, row in self.raw["compiler"].items():
            self.assertEqual(row["frag"], pins["shaders"][stage])
            self.assertEqual(
                [row[k] for k in trial.audit.COUNTERS],
                [24, 4, {"phase": 4567, "any": 4551, "show_any": 4679}[stage], 0, 0],
            )
        for key in ("rapid", "opposite", "diagonal", "programs", "held"):
            bad = copy.deepcopy(self.raw)
            if key == "rapid":
                bad[key][0]["results"]["swell_worker"]["wrong"].append(0)
            elif key == "opposite":
                bad[key][0]["step"][1] *= -1
            elif key == "diagonal":
                bad[key].reverse()
            elif key == "held":
                bad[key][0]["info"]["ids"] = bad["paired"][0]["info"]["ids"]
            else:
                bad[key]["swell"] = bad[key]["recovery"]
            with self.subTest(key=key), self.assertRaises(ValueError):
                trial.verify(bad)
