"""Lock the matched Finch comparison, including recovery exceptions."""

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
        import finch_direction as direction
        import finch_results as trial


@unittest.skipIf(np is None, "requires NumPy")
class FinchResults(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.raw = trial.read(trial.RECORD)
        cls.data = trial.verify(cls.raw)

    def test_texture_and_motion(self):
        audit = trial.audit
        for old, new, balanced in zip(
            trial.prior.BOTH, trial.BOTH, trial.tide.ORIGINAL[:2], strict=True
        ):

            def errors(row, key):
                return audit.glide.pool([row], key, "wide")

            for row in trial.directions(self.data):
                self.assertEqual(
                    row["results"][old]["phase"], row["results"][new]["phase"]
                )
                self.assertTrue(np.all(errors(row, new) < errors(row, old)))
                if row["case"][1]:
                    continue
                for ctrl in (balanced, "full"):
                    self.assertTrue(np.all(errors(row, new) < errors(row, ctrl)))
                a, b, c = [audit.crest.contrast([row], k) for k in (old, new, balanced)]
                self.assertGreater((b - a) / (c - a), 0.24)
                self.assertLess(b, c)
            for row in self.data["diagonal"] + self.data["sizes"]:
                if abs(row["step"][0]) == 1:
                    self.assertEqual(row["results"][old], row["results"][new])
                else:
                    self.assertTrue(np.all(errors(row, new) < errors(row, old)))
                    self.assertGreater(
                        audit.crest.contrast([row], new),
                        audit.crest.contrast([row], old),
                    )
            for covered in (False, True):
                for name, rows in audit.pans(self.data, covered):
                    if name in ("original", "all"):
                        self.assertTrue(
                            np.all(
                                audit.glide.pool(rows, new, "wide")
                                < audit.glide.pool(rows, old, "wide")
                            )
                        )
                        self.assertGreater(
                            audit.crest.contrast(rows, new),
                            audit.crest.contrast(rows, old),
                        )
            for group in ("spacing", "reverse", "ratios", "orders"):
                for r in self.data[group]:
                    if new in r["results"]:
                        self.assertEqual(r["results"][new], r["results"][old])

    def test_horizontal_cycle_cost(self):
        # The original six average over the horizontal 1.25 pixel step.
        row = self.data["wide"][2]
        self.assertEqual(row["step"], [1.25, 0])
        for old, new in zip(trial.prior.BOTH, trial.BOTH, strict=True):
            before, after = [
                trial.audit.glide.pool([row], key, "wide") for key in (old, new)
            ]
            self.assertGreater(after[2], before[2])
            self.assertLess(after[2], 1.006 * before[2])

    def test_recovery(self):
        def missed(rows):
            return [trial.audit.recovery(rows, arm)[1] for arm in trial.WORKERS]

        self.assertEqual(
            missed([r for g in trial.tide.EVENTS for r in self.data[g]]), [350, 350]
        )
        self.assertEqual(missed(self.data["rapid"]), [50, 50])
        self.assertEqual(missed(self.data["unseen"]), [47, 47])
        self.assertEqual(
            self.data["unseen"][6]["results"]["finch_worker"]["wrong"],
            list(range(24, 29)),
        )
        for group, expected in {
            "paired": [[149, 149], [218, 218]],
            "held": [[201, 197], [234, 234]],
            "confirm": [[157, 157], [202, 202]],
            "final": [[158, 158], [213, 213]],
            "challenge": [[105, 105], [231, 231]],
            "drift": [[75, 75], [100, 100]],
            "repeat": [[72, 72], [106, 106]],
            "cross": [[77, 77], [81, 81]],
            "advance": [[79, 79], [157, 155]],
            "rotate": [[56, 56], [94, 94]],
            "turn": [[69, 69], [84, 84]],
            "passage": [[114, 114], [70, 70]],
            "channel": [[103, 103], [76, 74]],
            "sound": [[48, 48], [36, 36]],
            "shoal": [[40, 40], [41, 41]],
        }.items():
            self.assertEqual(
                [missed(self.data[group][i::2]) for i in range(2)], expected
            )

    def test_three_previous_regressions(self):
        cases = (
            ("held", 30, [23, 24, 25, 26, 27, 28], [23, 27]),
            ("advance", 59, [20, 21, 25, 27, 30, 31], [20, 21, 30, 31]),
            ("channel", 55, [25, 26], []),
        )
        for group, i, a, b in cases:
            with self.subTest(group=group, index=i):
                rows = self.data[group][i]["results"]
                self.assertEqual([rows[arm]["wrong"] for arm in trial.WORKERS], [a, b])
        for g in ("cross", "rotate"):
            for arm in trial.WORKERS:
                self.assertEqual(self.data[g][43]["results"][arm]["wrong"], [])

    def test_matched_pairs(self):
        paired = [
            r
            for g in trial.BANKS
            for r in self.data[g]
            if r["event"] in ("triple", "triple-speed")
        ]
        self.assertEqual(len(paired), 420)
        self.assertEqual(
            trial.paired_counts(paired), (188, [50, 51], 1539, [1151, 1153])
        )
        for g in trial.fresh.BANKS:
            for r in self.data[g]:
                self.assertEqual(*[r["results"][arm] for arm in trial.WORKERS])

    def test_different_phase_before_a_matched_pair(self):
        rows = copy.deepcopy(self.data["paired"][:6])
        v = rows[-1]["results"]["finch_worker"]
        v["phase"] = str((int(v["phase"][0]) + 1) % 4) + v["phase"][1:]
        with self.assertRaises(ValueError):
            trial.prior.prior.prior.prior.shared_starts(rows, 6, trial.WORKERS)

    def test_recent_direction(self):
        quad = direction.base.QUAD
        baseline = trial.finch.sources(trial.finch.profile())
        changed = direction.sources()
        self.assertEqual({k for k in baseline if baseline[k] != changed[k]}, {quad})
        self.assertEqual(
            direction.base.r.pins(changed)[quad],
            "766047ef42e008c3fbfaae3c965702299a0ab84c2fbd9af03e6f3933bfc21be9",
        )
        self.assertNotEqual(direction.PROGRAM, trial.programs()["finch"])
        cases = list(direction.cases(self.data))
        self.assertEqual(len(cases), 24)
        self.assertEqual(sum(name == "cove" for name, _ in cases), 10)
        # The control must replay one executable on every path, with the
        # comparison label used only for selecting expected results.
        self.assertEqual([cases[i][0] for i in (2, 4, 18)], ["cove", "finch", "finch"])
        for i, (name, row) in enumerate(cases):
            if name != "cove" or i in (2, 5, 7):
                continue
            for old, new in zip(trial.prior.BOTH, trial.BOTH, strict=True):
                self.assertEqual(row["results"][old], row["results"][new])
        with self.assertRaises(ValueError):
            list(direction.cases({**self.data, "opposite": []}))

    def test_training_overlap(self):
        ids = set(self.data["sound"][0]["info"]["ids"])
        seen = trial.training_overlap(self.data, ids)
        self.assertEqual(seen["sound"], (12, 384))
        self.assertEqual(seen["shoal"], (0, 384))
        self.assertEqual(seen["channel 55"][1], 12)
        with (
            patch.object(trial.training, "tiles", return_value=np.zeros((4, 192))),
            self.assertRaises(ValueError),
        ):
            trial.check_training(self.data, None)

    def test_identity_and_corruption(self):
        pins = trial.finch.profile()
        for stage, row in self.raw["compiler"].items():
            self.assertEqual(row["frag"], pins["shaders"][stage])
            self.assertEqual(
                [row[k] for k in trial.audit.COUNTERS],
                {
                    "phase": [24, 4, 5392, 0, 0],
                    "any": [24, 4, 4671, 0, 0],
                    "show_any": [37, 2, 4639, 0, 0],
                }[stage],
            )
        for key in (
            "sound",
            "shoal",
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
                if key == "sound":
                    bad[key][0]["offset"][-1] -= 1
                elif key == "shoal":
                    bad[key][0]["info"]["ids"] = bad["sound"][0]["info"]["ids"]
                elif key == "sizes":
                    bad[key][0]["size"] = [1280, 720]
                elif key == "turn":
                    bad[key][2]["offset"][25] -= 1
                elif key == "drift":
                    bad[key][0]["results"]["finch_worker"]["wrong"].append(0)
                elif key == "opposite":
                    bad[key][0]["step"][1] *= -1
                elif key == "diagonal":
                    bad[key].reverse()
                elif key == "advance":
                    bad[key][0]["info"]["ids"] = bad["drift"][0]["info"]["ids"]
                elif key == "rotate":
                    bad[key][0]["inputs"]["input"] = bad["repeat"][0]["inputs"]["input"]
                else:
                    bad[key]["finch"] = bad[key]["cove"]
                with self.assertRaises(ValueError):
                    trial.verify(bad)
