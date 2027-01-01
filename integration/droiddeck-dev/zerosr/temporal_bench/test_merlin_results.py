"""The next draw may break a tie. It must never alter a past decision."""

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
        import merlin_replay as replay
        import merlin_results as results


@unittest.skipIf(np is None, "requires NumPy")
class MerlinResults(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.short, cls.large, cls.pans = results.load()
        cls.data = results.report(cls.short, cls.large, cls.pans)

    def test_two_kinds_of_start(self):
        p = self.data["pairs"]
        for name in results.CANDIDATES:
            self.assertEqual(p["onset"][name][2:], (0, 0))
            self.assertEqual(sum(p["onset"][name][:2]), len(self.short))
        self.assertEqual(p["next"]["kestrel"], (0, 140, 0, 0))
        self.assertEqual(p["next"]["merlin"], (133, 142, 131, 125))
        for tag in ("full", "first", "second"):
            self.assertGreater(p[tag]["merlin"][2], p[tag]["kestrel"][2])
            self.assertGreater(p[tag]["merlin"][3], p[tag]["kestrel"][3])

    def test_measured_history_lengths(self):
        for group, leads, count, tag in (
            ("short", [1, 2, 3, 4, 5, 6], 24, "first"),
            ("full", [1, 2, 3, 4, 7, 9], 8, "full"),
        ):
            history = self.data["lead"][group]
            self.assertEqual(list(history), leads)
            for name in results.CANDIDATES:
                rows = [v[name] for v in history.values()]
                self.assertTrue(all(0 <= n <= count for row in rows for n in row))
                self.assertEqual(
                    tuple(map(sum, zip(*rows, strict=True))),
                    self.data["pairs"][tag][name],
                )

    def test_second_burst_is_scored_at_its_own_arrival(self):
        row = {
            "second-triple": {
                "results": {"v": {"wrong": [24, 25, 27, 31], "ms": list(range(8))}}
            }
        }
        score = results.comparison([row], ["v"], row)["second-triple"]["v"]
        self.assertEqual(
            [score[k] for k in ("arrival", "wrong", "from_event", "ended_wrong")],
            [0, 4, 2, 1],
        )
        self.assertAlmostEqual(score["arrival_rms"], 3**0.5)
        self.assertAlmostEqual(score["remaining_rms"], 5**0.5)

    def test_two_directions_and_reverse_702(self):
        for i in (4, 22, 51):
            for route in results.ROUTES:
                metric = self.data["detail"][str(i)]
                candidate = metric["merlin_" + route]
                for name in ("balanced", "lark"):
                    reference = metric[name + "_" + route]
                    for a, b in zip(candidate[:4], reference[:4], strict=True):
                        self.assertLess(a, b)
                    self.assertGreater(candidate[4], reference[4])
                if i == 51:
                    self.assertGreater(candidate[4], metric["kestrel_" + route][4])
                if i == 22:
                    self.assertEqual(candidate, metric["display_" + route])
                    self.assertEqual(
                        metric["clock_" + route], metric["kestrel_" + route]
                    )

    def test_wrong_row_and_nonfinite_frame(self):
        for field, bad in (
            ("index", False),
            ("offset", [0] * 32),
            ("signatures", ["e" * 64] * 3),
        ):
            pair = copy.deepcopy(self.large[0])
            pair["triple"][field] = bad
            with self.assertRaises(ValueError):
                results.verify_pair(pair, 0)
        pair = copy.deepcopy(self.large[0])
        pair["triple"]["results"]["merlin_gpu"]["ms"][0] = float("nan")
        with self.assertRaises(ValueError):
            results.verify_pair(pair, 0)

    def test_noncausal_replay(self):
        scene = copy.deepcopy(self.short[0])
        obj = scene["moving-twin"]["results"]["merlin"]
        obj["through"][1] = "3" * 64
        with self.assertRaises(ValueError):
            results.starts.verify(scene, results.CANDIDATES, 0)

    def test_control_and_ablation_identity(self):
        ref = json.loads(results.rtx.RECORD.read_bytes())["pan"][
            results.rtx.PAN.index(4)
        ]
        for key in ("kestrel_gpu", "merlin_worker", "clock_gpu", "display_gpu"):
            row = copy.deepcopy(results.read("detail")["4"])
            r = row["results"][key]
            r["phase"] = "1" * 25
            with self.assertRaises(ValueError):
                results.verify_pan(row, 4, ref)

    def test_replay_rejects_missing_or_extra_controls(self):
        paths = {"kestrel": None, "merlin": None}
        for panel, i, e in (
            ("pairs", 48, "triple"),
            ("short", True, "steady"),
            ("detail", 4, None),
            ("detail", 10, "steady"),
        ):
            with self.assertRaises(ValueError):
                replay.replay(None, None, paths, panel, i, e)
        with self.assertRaises(ValueError):
            replay.replay(None, None, {**paths, "other": None}, "short", 1, "triple")

    def test_manifest_rejects_changed_record(self):
        with (
            patch.object(results, "INDEX", HERE / "recurrent_merlin.json"),
            self.assertRaises(ValueError),
        ):
            results.manifest()
        for name in ("phase", "tally", "any", "show_any"):
            report = results.manifest()["compiler"][name]
            self.assertEqual(report["frag"], results.trial.profile()["shaders"][name])
            self.assertEqual(
                report["stats"]["LDP Count"] + report["stats"]["STP Count"], 0
            )
