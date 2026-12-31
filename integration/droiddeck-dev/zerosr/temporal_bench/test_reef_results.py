"""Lock the matched Reef comparison, including recovery exceptions."""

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
        import reef_results as trial


@unittest.skipIf(np is None, "requires NumPy")
class ReefResults(unittest.TestCase):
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
                        self.assertLess(after[1], before[1])
                        self.assertGreater(after[2], before[2])
                        self.assertLess(after[3], before[3])
                    else:
                        self.assertTrue(np.all(np.abs(after / before - 1) < 0.0001))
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
            self.data["unseen"][6]["results"]["reef_worker"]["wrong"],
            list(range(24, 29)),
        )
        for group, expected in {
            "paired": [[157, 157], [219, 218]],
            "held": [[208, 208], [239, 234]],
            "confirm": [[162, 162], [204, 202]],
            "final": [[164, 164], [217, 213]],
            "challenge": [[115, 115], [241, 231]],
            "drift": [[75, 75], [103, 100]],
            "repeat": [[72, 72], [108, 106]],
            "cross": [[81, 81], [96, 81]],
            "advance": [[79, 79], [158, 155]],
            "rotate": [[66, 66], [104, 94]],
            "turn": [[82, 82], [88, 84]],
        }.items():
            self.assertEqual(
                [missed(self.data[group][i::2]) for i in range(2)], expected
            )

    def test_braking_control(self):
        rows = self.raw["brake"]
        self.assertEqual(sum(v[0] for v in rows.values()), 2256)
        self.assertEqual(set(rows), set(trial.REPEAT))
        for group in trial.REPEAT:
            for row in self.data[group]:
                for a, b in zip(trial.prior.BOTH, trial.BRAKE, strict=True):
                    if a in row["results"]:
                        self.assertEqual(row["results"][a], row["results"][b])

    def test_first_arrivals(self):
        for g, pin in {
            "paired": (78, [57, 57], 533, [348, 348]),
            "held": (78, [46, 46], 533, [326, 328]),
            "confirm": (87, [53, 53], 593, [376, 377]),
            "final": (78, [56, 56], 527, [352, 355]),
            "challenge": (78, [62, 62], 533, [367, 376]),
            "drift": (42, [29, 29], 299, [191, 193]),
            "repeat": (42, [30, 30], 299, [192, 193]),
            "cross": (46, [28, 30], 342, [204, 216]),
            "advance": (44, [24, 24], 312, [154, 155]),
            "rotate": (44, [30, 31], 324, [211, 219]),
            "turn": (45, [23, 23], 268, [197, 199]),
        }.items():
            self.assertEqual(trial.paired_counts(self.data[g]), pin)
        for g in ("cross", "rotate"):
            for i in (42, 43):
                r = self.data[g][i]["results"]
                self.assertEqual(
                    r["wake_worker"]["wrong"], [25, 26, 27, 29, 30] if i == 43 else []
                )
                self.assertEqual(r["reef_worker"]["wrong"], [])
                if i == 42:
                    self.assertEqual(r["wake_worker"], r["reef_worker"])
        # Keep the successful explanation of the second real burst.
        for key in trial.WORKERS:
            self.assertEqual(self.data["turn"][0]["results"][key]["wrong"], [29])
        for row in self.data["turn"]:
            if row["event"].startswith("triple"):
                self.assertEqual(
                    row["results"]["wake_worker"], row["results"]["reef_worker"]
                )

    def test_neighboring_sizes(self):
        for row in self.data["sizes"]:
            for old, brake, new in zip(
                trial.prior.BOTH, trial.BRAKE, trial.BOTH, strict=True
            ):
                a, b, c = [
                    trial.audit.glide.pool([row], k, "wide") for k in (old, brake, new)
                ]
                if row["step"][0] > 0:
                    self.assertTrue(np.all(c < a))
                    self.assertTrue(np.all(c < b))
                elif row["size"] == [1248, 702]:
                    self.assertEqual(row["results"][old], row["results"][new])
                else:
                    self.assertTrue(np.all(c > a))
                    self.assertLess(max(c / a - 1), 0.001)

    def test_different_phase_before_a_matched_pair(self):
        rows = copy.deepcopy(self.data["paired"][:6])
        v = rows[-1]["results"]["reef_worker"]
        v["phase"] = str((int(v["phase"][0]) + 1) % 4) + v["phase"][1:]
        with self.assertRaises(ValueError):
            trial.prior.prior.shared_starts(rows, 6, trial.WORKERS)

    def test_identity_and_corruption(self):
        pins = trial.reef.profile()
        for stage, row in self.raw["compiler"].items():
            self.assertEqual(row["frag"], pins["shaders"][stage])
            self.assertEqual(
                [row[k] for k in trial.audit.COUNTERS],
                [24, 4, {"phase": 4908, "any": 4551, "show_any": 4679}[stage], 0, 0],
            )
        for key in (
            "brake",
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
                if key == "brake":
                    bad[key]["wide"][1] = "0" * 64
                elif key == "sizes":
                    bad[key][0]["size"] = [1280, 720]
                elif key == "turn":
                    bad[key][2]["offset"][25] -= 1
                elif key == "drift":
                    bad[key][0]["results"]["reef_worker"]["wrong"].append(0)
                elif key == "opposite":
                    bad[key][0]["step"][1] *= -1
                elif key == "diagonal":
                    bad[key].reverse()
                elif key == "advance":
                    bad[key][0]["info"]["ids"] = bad["drift"][0]["info"]["ids"]
                elif key == "rotate":
                    bad[key][0]["inputs"]["input"] = bad["repeat"][0]["inputs"]["input"]
                else:
                    bad[key]["reef"] = bad[key]["wake"]
                with self.assertRaises(ValueError):
                    trial.verify(bad)

    def test_diagnostic_source_and_coverage(self):
        files = trial.taper_sources()
        trained = trial.reef.sources(trial.reef.profile())
        self.assertEqual(
            {k for k in files if files[k] != trained[k]}, {trial.reef.flint.base.QUAD}
        )
        rows = trial.taper_pans(self.data)
        self.assertEqual(len(rows), 10)
        for row in rows:
            for route in ("gpu", "worker"):
                a = row["results"]["taper_" + route]
                b = row["results"]["wake_" + route]
                if row.get("size") == [1312, 738] and row["step"][0] < 0:
                    self.assertEqual(a, b)
                if row["case"] == [4, False] and not row.get("size"):
                    self.assertTrue(
                        np.all(
                            trial.audit.glide.pool([row], "taper_" + route, "wide")
                            < trial.audit.glide.pool([row], "wake_" + route, "wide")
                        )
                    )

    def test_no_lost_arrivals(self):
        paired = [r for g in trial.BANKS for r in self.data[g]]
        self.assertEqual(
            trial.paired_counts(paired), (662, [438, 441], 4563, [2918, 2959])
        )
        for r in paired[::2]:
            self.assertEqual(r["results"]["wake_worker"], r["results"]["reef_worker"])
        changes = 0
        for g in (*trial.EVENTS, trial.NEW, *trial.BANKS):
            for i, r in enumerate(self.data[g]):
                before, after = (r["results"][k] for k in trial.WORKERS)
                if before == after:
                    continue
                changes += 1
                with self.subTest(group=g, clip=i):
                    self.assertLess(set(after["wrong"]), set(before["wrong"]))
                    self.assertLessEqual(np.mean(after["ms"]), np.mean(before["ms"]))
        self.assertEqual(changes, 37)
