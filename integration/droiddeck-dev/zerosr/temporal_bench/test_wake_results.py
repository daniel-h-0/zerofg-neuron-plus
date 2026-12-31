"""Lock the matched Wake comparison, including recovery exceptions."""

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
        import wake_results as trial


@unittest.skipIf(np is None, "requires NumPy")
class WakeResults(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.raw = trial.read(trial.RECORD)
        cls.data = trial.verify(cls.raw)

    def test_texture_and_motion(self):
        audit = trial.audit
        for old, new, balanced in zip(
            trial.prior.BOTH, trial.BOTH, trial.tide.ORIGINAL[:2], strict=True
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
                    # The secondary reverses are mixed. Keep those small
                    # differences visible separately from the primary win.
                    before = audit.glide.pool([row], old, "wide")
                    after = audit.glide.pool([row], new, "wide")
                    self.assertTrue(np.all(np.abs(after / before - 1) < 0.00031))
                    if row["case"][0] == 2:
                        self.assertGreater(after[1], before[1])
                        if new == "wake_gpu":
                            self.assertGreater(after[2], before[2])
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
            missed([r for g in trial.tide.EVENTS for r in self.data[g]]), [358, 350]
        )
        self.assertEqual(missed(self.data["rapid"]), [50, 50])
        self.assertEqual(missed(self.data["unseen"]), [47, 47])
        self.assertEqual(
            self.data["unseen"][6]["results"]["wake_worker"]["wrong"],
            list(range(24, 29)),
        )
        for group, expected in {
            "paired": [[157, 157], [225, 219]],
            "held": [[214, 208], [255, 239]],
            "confirm": [[167, 162], [213, 204]],
            "final": [[180, 164], [239, 217]],
            "challenge": [[124, 115], [252, 241]],
            "drift": [[79, 75], [108, 103]],
            "repeat": [[89, 72], [117, 108]],
            "cross": [[83, 81], [102, 96]],
            "advance": [[82, 79], [164, 158]],
            "rotate": [[67, 66], [116, 104]],
        }.items():
            self.assertEqual(
                [missed(self.data[group][i::2]) for i in range(2)], expected
            )

    def test_braking_control(self):
        rows = self.data["brake"]
        self.assertEqual(len(rows), 6)
        for row in rows:
            for ref, main, braked in zip(
                trial.prior.BOTH, trial.BOTH, trial.BRAKE_ARMS, strict=True
            ):
                if row.get("size") == [1312, 738] and row["step"][0] > 0:
                    before, after = [
                        trial.audit.glide.pool([row], k, "wide") for k in (ref, braked)
                    ]
                    self.assertTrue(np.all(after[:3] < before[:3]))
                else:
                    self.assertEqual(row["results"][main], row["results"][braked])

    def test_first_arrivals(self):
        for g, pin in {
            "paired": (78, [55, 57], 533, [343, 348]),
            "held": (78, [40, 46], 533, [306, 326]),
            "confirm": (87, [48, 53], 593, [362, 376]),
            "final": (78, [51, 56], 527, [323, 352]),
            "challenge": (78, [56, 62], 533, [345, 367]),
            "drift": (42, [27, 29], 299, [187, 191]),
            "repeat": (42, [28, 30], 299, [173, 192]),
            "cross": (46, [24, 28], 342, [202, 204]),
            "advance": (44, [23, 24], 312, [151, 154]),
            "rotate": (44, [24, 30], 324, [205, 211]),
        }.items():
            self.assertEqual(trial.paired_counts(self.data[g]), pin)
        for group, i, before, after in (
            ("drift", 74, [27, 30, 31], [27]),
            ("cross", 42, [29], []),
            ("cross", 43, [25, 26, 27, 29], [25, 26, 27, 29, 30]),
        ):
            results = self.data[group][i]["results"]
            self.assertEqual(
                [results[k]["wrong"] for k in trial.WORKERS], [before, after]
            )

    def test_neighboring_sizes(self):
        rows = self.data["sizes"]
        for row in rows:
            for old, new in zip(trial.prior.BOTH, trial.BOTH, strict=True):
                if row["size"] == [1312, 738] and row["step"][0] > 0:
                    self.assertTrue(
                        np.all(
                            trial.audit.glide.pool([row], new, "wide")
                            > trial.audit.glide.pool([row], old, "wide")
                        )
                    )
                    self.assertLess(
                        trial.audit.crest.contrast([row], new),
                        trial.audit.crest.contrast([row], old),
                    )
                else:
                    self.assertEqual(row["results"][old], row["results"][new])
        for key in ("size", "truth", "step", "inputs", "results"):
            bad = copy.deepcopy(rows)
            bad[0][key] = bad[1 if key in ("truth", "step", "results") else 2][key]
            with self.assertRaises(ValueError):
                trial.check_sizes(bad, self.data)

    def test_different_phase_before_a_matched_pair(self):
        rows = copy.deepcopy(self.data["paired"][:6])
        v = rows[-1]["results"]["wake_worker"]
        v["phase"] = str((int(v["phase"][0]) + 1) % 4) + v["phase"][1:]
        with self.assertRaises(ValueError):
            trial.prior.shared_starts(rows, 6, trial.WORKERS)

    def test_identity_and_corruption(self):
        pins = trial.wake.profile()
        for stage, row in self.raw["compiler"].items():
            self.assertEqual(row["frag"], pins["shaders"][stage])
            self.assertEqual(
                [row[k] for k in trial.audit.COUNTERS],
                [24, 4, {"phase": 4828, "any": 4551, "show_any": 4679}[stage], 0, 0],
            )
        for key in (
            "brake",
            "drift",
            "opposite",
            "diagonal",
            "programs",
            "advance",
            "rotate",
        ):
            with self.subTest(key=key):
                bad = {**self.raw, key: copy.deepcopy(self.raw[key])}
                if key == "brake":
                    bad[key][0]["results"]["brake_gpu"]["phase"] = "3" * 25
                elif key == "drift":
                    bad[key][0]["results"]["wake_worker"]["wrong"].append(0)
                elif key == "opposite":
                    bad[key][0]["step"][1] *= -1
                elif key == "diagonal":
                    bad[key].reverse()
                elif key == "advance":
                    bad[key][0]["info"]["ids"] = bad["drift"][0]["info"]["ids"]
                elif key == "rotate":
                    bad[key][0]["inputs"]["input"] = bad["repeat"][0]["inputs"]["input"]
                else:
                    bad[key]["wake"] = bad[key]["surf"]
                with self.assertRaises(ValueError):
                    trial.verify(bad)
