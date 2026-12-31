"""Lock the matched Surf comparison, including recovery exceptions."""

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
        import surf_results as trial


@unittest.skipIf(np is None, "requires NumPy")
class SurfResults(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.raw = trial.read(trial.RECORD)
        cls.data = trial.verify(cls.raw)

    def test_texture_and_motion(self):
        audit = trial.audit
        for old, new, balanced in zip(
            trial.prior.BOTH, trial.BOTH, trial.prior.prior.ORIGINAL[:2], strict=True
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
                            audit.glide.pool([row], new, "wide")
                            < audit.glide.pool([row], ref, "wide")
                        )
                    )
                contrast = [
                    audit.crest.contrast([row], k) for k in (old, new, balanced, "full")
                ]
                self.assertLess(max(contrast[0], contrast[3]), contrast[1])
                self.assertLess(contrast[1], contrast[2])
            for row in self.data["diagonal"]:
                if row["step"][0] > 0:
                    self.assertEqual(row["results"][old], row["results"][new])
                else:
                    self.assertGreater(
                        audit.crest.contrast([row], new),
                        audit.crest.contrast([row], old),
                    )
                    self.assertTrue(
                        np.all(
                            audit.glide.pool([row], new, "wide")
                            < audit.glide.pool([row], old, "wide")
                        )
                    )
            for row in self.data["wide"]:
                if row["case"] != [4, False]:
                    self.assertEqual(row["results"][new], row["results"][old])
            for group in ("spacing", "reverse", "ratios", "orders"):
                for r in self.data[group]:
                    if new in r["results"]:
                        self.assertEqual(r["results"][new], r["results"][old])

    def test_recovery(self):
        def missed(rows):
            return [trial.audit.recovery(rows, arm)[1] for arm in trial.WORKERS]

        self.assertEqual(
            missed([r for g in trial.prior.prior.EVENTS for r in self.data[g]]),
            [362, 358],
        )
        self.assertEqual(missed(self.data["rapid"]), [50, 50])
        self.assertEqual(missed(self.data["unseen"]), [49, 47])
        self.assertEqual(
            self.data["unseen"][6]["results"]["surf_worker"]["wrong"],
            list(range(24, 29)),
        )
        for group, expected in {
            "paired": [[165, 157], [261, 225]],
            "held": [[225, 214], [294, 255]],
            "confirm": [[167, 167], [235, 213]],
            "final": [[180, 180], [240, 239]],
            "challenge": [[125, 124], [248, 252]],
            "drift": [[77, 79], [131, 108]],
            "repeat": [[89, 89], [134, 117]],
            "cross": [[82, 83], [125, 102]],
        }.items():
            self.assertEqual(
                [missed(self.data[group][i::2]) for i in range(2)], expected
            )

    def test_different_phase_before_a_matched_pair(self):
        rows = copy.deepcopy(self.data["paired"][:6])
        v = rows[-1]["results"]["surf_worker"]
        v["phase"] = str((int(v["phase"][0]) + 1) % 4) + v["phase"][1:]
        with self.assertRaises(ValueError):
            trial.shared_starts(rows, 6)

    def test_isolated_rules_keep_the_same_inputs(self):
        controls = self.raw["isolation"]
        for group, i in (("drift", 74), ("cross", 42), ("repeat", 51)):
            item = controls[group][i]["results"]
            expected = self.data[group][i]["results"]
            match = "pace" if group == "repeat" else "triple"
            other = "triple" if match == "pace" else "pace"
            self.assertEqual(item[match]["wrong"], expected["surf_worker"]["wrong"])
            self.assertEqual(item[other]["wrong"], expected["swell_worker"]["wrong"])
            self.assertNotEqual(item[match]["wrong"], item[other]["wrong"])
        for tag in ("input", "executable"):
            bad = copy.deepcopy(controls)
            if tag == "input":
                bad["drift"][0]["input"] = bad["repeat"][0]["input"]
            else:
                bad["executable"]["pace"] = bad["executable"]["triple"]
            with self.assertRaises(ValueError):
                trial.verify_controls(bad, self.data)

    def test_identity_and_corruption(self):
        pins = trial.surf.profile()
        for stage, row in self.raw["compiler"].items():
            self.assertEqual(row["frag"], pins["shaders"][stage])
            self.assertEqual(
                [row[k] for k in trial.audit.COUNTERS],
                [24, 4, {"phase": 4653, "any": 4551, "show_any": 4679}[stage], 0, 0],
            )
        for key in ("drift", "opposite", "diagonal", "programs", "repeat", "cross"):
            with self.subTest(key=key):
                bad = {**self.raw, key: copy.deepcopy(self.raw[key])}
                if key == "drift":
                    bad[key][0]["results"]["surf_worker"]["wrong"].append(0)
                elif key == "opposite":
                    bad[key][0]["step"][1] *= -1
                elif key == "diagonal":
                    bad[key].reverse()
                elif key == "repeat":
                    bad[key][0]["info"]["ids"] = bad["drift"][0]["info"]["ids"]
                elif key == "cross":
                    bad[key][0]["inputs"]["input"] = bad["repeat"][0]["inputs"]["input"]
                else:
                    bad[key]["surf"] = bad[key]["swell"]
                with self.assertRaises(ValueError):
                    trial.verify(bad)
