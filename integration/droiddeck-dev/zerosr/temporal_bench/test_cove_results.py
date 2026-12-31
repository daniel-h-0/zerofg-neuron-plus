"""Lock the matched Cove comparison, including recovery exceptions."""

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
        import cove_results as trial


@unittest.skipIf(np is None, "requires NumPy")
class CoveResults(unittest.TestCase):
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
                    before = audit.glide.pool([row], old, "wide")
                    after = audit.glide.pool([row], new, "wide")
                    if row["case"][0] == 2:
                        self.assertTrue(np.all(after < before))
                        self.assertLess(
                            after[2],
                            audit.glide.pool(
                                [row], old.replace("reef", "wake"), "wide"
                            )[2],
                        )
                    else:
                        self.assertEqual(
                            row["results"][old.replace("reef", "wake")],
                            row["results"][new],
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
            missed([r for g in trial.tide.EVENTS for r in self.data[g]]), [350, 350]
        )
        self.assertEqual(missed(self.data["rapid"]), [50, 50])
        self.assertEqual(missed(self.data["unseen"]), [47, 47])
        self.assertEqual(
            self.data["unseen"][6]["results"]["cove_worker"]["wrong"],
            list(range(24, 29)),
        )
        for group, expected in {
            "paired": [[157, 149], [218, 218]],
            "held": [[208, 201], [234, 234]],
            "confirm": [[162, 157], [202, 202]],
            "final": [[164, 158], [213, 213]],
            "challenge": [[115, 105], [231, 231]],
            "drift": [[75, 75], [100, 100]],
            "repeat": [[72, 72], [106, 106]],
            "cross": [[81, 77], [81, 81]],
            "advance": [[79, 79], [155, 157]],
            "rotate": [[66, 56], [94, 94]],
            "turn": [[82, 69], [84, 84]],
            "passage": [[135, 114], [70, 70]],
            "channel": [[134, 103], [74, 76]],
        }.items():
            self.assertEqual(
                [missed(self.data[group][i::2]) for i in range(2)], expected
            )

    def test_matched_pairs(self):
        expected = {
            "paired": (78, [57, 57], 533, [348, 355]),
            "held": (78, [46, 46], 533, [328, 335]),
            "confirm": (87, [53, 53], 593, [377, 380]),
            "final": (78, [56, 56], 527, [355, 360]),
            "challenge": (78, [62, 62], 533, [376, 383]),
            "drift": (42, [29, 29], 299, [193, 193]),
            "repeat": (42, [30, 30], 299, [193, 193]),
            "cross": (46, [30, 30], 342, [216, 220]),
            "advance": (44, [24, 24], 312, [155, 155]),
            "rotate": (44, [31, 31], 324, [219, 229]),
            "turn": (45, [23, 28], 268, [199, 210]),
            "passage": (60, [6, 14], 510, [352, 371]),
            "channel": (50, [7, 12], 374, [259, 278]),
        }
        self.assertEqual(set(expected), set(trial.BANKS))
        for group, counts in expected.items():
            self.assertEqual(trial.paired_counts(self.data[group]), counts)
        for group in ("cross", "rotate"):
            for k in trial.WORKERS:
                self.assertFalse(self.data[group][43]["results"][k]["wrong"])
        for group in ("turn", "passage", "channel"):
            lost = [r for r in self.data[group] if r["event"] == "triple"]
            a, b = [trial.audit.recovery(lost, k) for k in trial.WORKERS]
            self.assertGreater(a[1], b[1])
            self.assertLess(a[2], b[2])
            self.assertGreater(a[4], b[4])
        for row in self.data["sizes"]:
            for old, new in zip(trial.prior.BOTH, trial.BOTH, strict=True):
                a, b = [trial.audit.glide.pool([row], k, "wide") for k in (old, new)]
                if row["step"][0] < 0:
                    self.assertEqual(
                        row["results"][old.replace("reef", "wake")], row["results"][new]
                    )
                if row["size"] == [1312, 738]:
                    self.assertTrue(np.all(b < a))
                elif row["step"][0] < 0:
                    self.assertEqual(row["results"][old], row["results"][new])
                else:
                    self.assertLess(b[2], a[2])
                    self.assertGreater(b[1], a[1])

    def test_different_phase_before_a_matched_pair(self):
        rows = copy.deepcopy(self.data["paired"][:6])
        v = rows[-1]["results"]["cove_worker"]
        v["phase"] = str((int(v["phase"][0]) + 1) % 4) + v["phase"][1:]
        with self.assertRaises(ValueError):
            trial.prior.prior.prior.shared_starts(rows, 6, trial.WORKERS)

    def test_identity_and_corruption(self):
        pins = trial.cove.profile()
        for stage, row in self.raw["compiler"].items():
            self.assertEqual(row["frag"], pins["shaders"][stage])
            self.assertEqual(
                [row[k] for k in trial.audit.COUNTERS],
                [24, 4, {"phase": 5232, "any": 4551, "show_any": 4679}[stage], 0, 0],
            )
        for key in (
            "passage",
            "channel",
            "drift",
            "opposite",
            "diagonal",
            "programs",
            "advance",
            "rotate",
            "turn",
            "sizes",
        ):
            with self.subTest(key=key):
                bad = {**self.raw, key: copy.deepcopy(self.raw[key])}
                if key == "passage":
                    bad[key][0]["offset"][-1] -= 1
                elif key == "channel":
                    bad[key][0]["info"]["ids"] = bad["passage"][0]["info"]["ids"]
                elif key == "sizes":
                    bad[key][0]["size"] = [1280, 720]
                elif key == "turn":
                    bad[key][2]["offset"][25] -= 1
                elif key == "drift":
                    bad[key][0]["results"]["cove_worker"]["wrong"].append(0)
                elif key == "opposite":
                    bad[key][0]["step"][1] *= -1
                elif key == "diagonal":
                    bad[key].reverse()
                elif key == "advance":
                    bad[key][0]["info"]["ids"] = bad["drift"][0]["info"]["ids"]
                elif key == "rotate":
                    bad[key][0]["inputs"]["input"] = bad["repeat"][0]["inputs"]["input"]
                else:
                    bad[key]["cove"] = bad[key]["reef"]
                with self.assertRaises(ValueError):
                    trial.verify(bad)

    def test_disputed_acceleration_and_cubic_control(self):
        speed = self.data["channel"][55]["results"]
        self.assertEqual(speed["reef_worker"]["wrong"], [])
        self.assertEqual(speed["cove_worker"]["wrong"], [25, 26])
        rows = trial.cubic_pans(self.data)
        self.assertEqual(len(rows), 8)
        for old, new in zip(trial.BOTH, trial.CUBIC_ARMS, strict=True):
            for row in rows[:2]:
                self.assertTrue(
                    np.all(
                        trial.audit.glide.pool([row], new, "wide")
                        < trial.audit.glide.pool(
                            [row], old.replace("cove", "reef"), "wide"
                        )
                    )
                )
                self.assertGreater(
                    trial.audit.crest.contrast([row], new),
                    trial.audit.crest.contrast([row], old),
                )
            for row in rows[2:4]:
                self.assertGreater(
                    trial.audit.glide.pool([row], new, "wide")[2],
                    trial.audit.glide.pool([row], old, "wide")[2],
                )
        with self.assertRaises(ValueError):
            trial.check_cubic([], self.data)
