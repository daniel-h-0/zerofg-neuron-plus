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
        import tide_results as trial


@unittest.skipIf(np is None, "requires NumPy")
class TideResults(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.raw = trial.read(trial.RECORD)
        cls.data = trial.verify(cls.raw)

    def test_detail_and_motion(self):
        a = trial.audit
        for old, new, balanced in zip(
            a.prior.BOTH, trial.BOTH, trial.ORIGINAL[:2], strict=True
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

    def test_extra_pans(self):
        a = trial.audit
        exceptions = []
        for i, row in enumerate(self.data["diagonal"]):
            old, new = (a.glide.pool([row], k, "wide") for k in trial.WORKERS)
            self.assertTrue(np.all(new[[0, 1, 3]] <= old[[0, 1, 3]]))
            if new[2] > old[2]:
                exceptions.append(i)
        self.assertEqual(exceptions, [3])

    def test_rapid_and_releases(self):
        before, after = trial.WORKERS
        changes = []
        rows = []
        for g in trial.EVENTS:
            for i, row in enumerate(self.data[g]):
                rows.append(row)
                old, new = (row["results"][key] for key in trial.WORKERS)
                if old == new:
                    continue
                changes.append((g, i))
                self.assertLess(set(new["wrong"]), set(old["wrong"]))
                self.assertLess(np.mean(new["ms"]), np.mean(old["ms"]))
        self.assertEqual(
            set(changes),
            {
                ("pilot", 22),
                ("fresh", 8),
                ("fresh", 25),
                ("resume", 3),
                ("resume", 7),
                ("resume", 19),
            },
        )
        self.assertEqual(len(rows), 552)
        rapid = [r for r in self.data["resume"] if r["event"] == "rapid"]
        for selected, expected in (
            (rows, (379, 364)),
            (rapid, (35, 24)),
            (self.data["rapid"], (56, 56)),
        ):
            self.assertEqual(
                tuple(trial.audit.recovery(selected, k)[1] for k in (before, after)),
                expected,
            )
        for r in self.data["rapid"]:
            self.assertEqual(r["results"][before], r["results"][after])

    def test_identity_and_corruption(self):
        pins = trial.tide.profile()
        for stage, row in self.raw["compiler"].items():
            self.assertEqual(row["frag"], pins["shaders"][stage])
            self.assertEqual(
                [row[k] for k in trial.audit.COUNTERS],
                [24, 4, {"phase": 4428, "any": 4551, "show_any": 4679}[stage], 0, 0],
            )
        for key in ("rapid", "opposite", "diagonal", "programs"):
            bad = copy.deepcopy(self.raw)
            if key == "rapid":
                bad[key][0]["results"]["tide_worker"]["wrong"].append(0)
            elif key == "opposite":
                bad[key][0]["step"][1] *= -1
            elif key == "diagonal":
                bad[key].reverse()
            else:
                bad[key]["tide"] = bad[key]["recovery"]
            with self.subTest(key=key), self.assertRaises(ValueError):
                trial.verify(bad)
