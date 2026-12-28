"""Check the game sample comparison and its opposite-ranking controls."""

import copy
import hashlib
import sys
import unittest
from pathlib import Path

BENCH = Path(__file__).resolve().parents[2] / "temporal_bench"
sys.path.insert(0, str(BENCH))
try:
    import camera_controls as controls
    import camera_pairs as pairs
finally:
    del sys.path[0]


class CameraPairs(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.captures, cls.gains, cls.worlds = controls.archives()

    def test_inputs(self):
        original = self.captures
        self.assertEqual(len(original["inputs"]), 40)
        self.assertEqual(len(original["cases"]), 63)
        for name, data in (("camera_samples", original), ("camera_truth", self.worlds)):
            self.assertEqual(
                hashlib.sha256((BENCH / (name + ".py")).read_bytes()).hexdigest(),
                data["scorer"],
            )
        for change in (
            "duplicate",
            "unselected",
            "labels",
            "missing",
            "strength",
            "score",
        ):
            damaged = copy.deepcopy(original)
            row = damaged["cases"][0]
            if change == "duplicate":
                damaged["cases"].append(row)
            elif change == "unselected":
                row["clip"] = next(
                    k for k, v in original["inputs"].items() if v["tiles"] < 16
                )
            elif change == "labels":
                row["labels"]["single"], row["labels"]["jitter"] = (
                    row["labels"]["jitter"],
                    row["labels"]["single"],
                )
            elif change == "missing":
                row["scores"].pop("jitter-npu13")
            elif change == "strength":
                damaged["profiles"]["single-gpu"]["sharp"] = 0.2
            else:
                row["scores"]["single-gpu"][0] = float("inf")
            with self.subTest(change=change), self.assertRaises(ValueError):
                pairs.validate(damaged)

    def test_originals(self):
        for game, route, mode, mean, wins, count in (
            ("skyrim", "gpu", "single", 1.54, 1, 39),
            ("ac7", "npu", "single", 7.67, 0, 24),
            ("skyrim", "npu", "jitter", -17.56, 39, 39),
            ("ac7", "gpu", "jitter", -10.07, 24, 24),
        ):
            delta, lower, cases = pairs.changes(self.captures, game, "all", route, mode)
            self.assertAlmostEqual(delta, mean, places=2)
            self.assertEqual((lower, cases), (wins, count))
        self.assertAlmostEqual(
            pairs.changes(self.captures, "ac7", "960x540", "gpu", "single")[0],
            11.27,
            places=2,
        )
        self.assertAlmostEqual(
            pairs.changes(self.captures, "ac7", "all", "gpu", "jitter", "common")[0],
            1.30,
            places=2,
        )
        self.assertLess(
            pairs.changes(
                self.captures, "skyrim", "all", "gpu", "single", method="bilinear"
            )[0],
            0,
        )
        for mode, base in (("jitter", "fsr"), ("single", "spatial"), ("single", "gpu")):
            with self.assertRaises(ValueError):
                pairs.pair("gpu", mode, base)

    def test_frozen_projection(self):
        for field, mean, count in (
            ("next", 3.27, 0),
            ("image", -4.87, 24),
            ("masked", -4.99, 24),
            ("plain", -4.83, 24),
        ):
            value, wins, total = controls.differences(
                self.worlds, "soft", "single-gpu", "single-full", field
            )
            self.assertEqual((wins, total), (count, 24))
            self.assertAlmostEqual(value, mean, places=2)
        for route, expected in (("gpu", -22.54), ("npu", -20.74)):
            value, wins, total = controls.differences(
                self.worlds,
                "raw",
                "jitter-" + route,
                "single-" + route,
                "image",
                "plain",
            )
            self.assertEqual((wins, total), (24, 24))
            self.assertAlmostEqual(value, expected, places=2)

    def test_unmatched_worlds(self):
        for change in ("centre", "preset", "packet", "missing", "plain", "truth"):
            damaged = copy.deepcopy(self.worlds)
            row = damaged["cases"][0]
            if change == "centre":
                row["centre"] = damaged["cases"][-1]["centre"]
            elif change == "preset":
                row["kind"] = "aa"
            elif change == "packet":
                row["packets"].pop("single_old")
            elif change == "missing":
                row["scores"].pop("jitter-same_npu")
            elif change == "plain":
                row["scores"]["jitter-gpu"][4] = 0
            else:
                row["scores"]["single-ideal"][3] = 1
            with self.subTest(change=change), self.assertRaises(ValueError):
                controls.validate_truth(damaged)

    def test_strength(self):
        changed = copy.deepcopy(self.gains)
        changed["cases"].reverse()
        with self.assertRaises(ValueError):
            controls.validate_strength(self.captures, changed)
        dropped = copy.deepcopy(self.gains)
        dropped["profiles"]["npu-50"]["worker"] = None
        with self.assertRaises(ValueError):
            controls.validate_strength(self.captures, dropped)
        ac7 = controls.predictions(self.captures, self.gains, "ac7", "gpu-50", "gpu")
        self.assertAlmostEqual(ac7[0], -7.18, places=2)
        self.assertEqual(ac7[1:], (24, 24))
        runs = controls.trajectories()
        for source, arm, column, mean in (
            ("direct", "gpu-50", 0, 0.89),
            ("coverage", "gpu-75", 1, -0.95),
            ("soft", "npu-50", 0, 7.50),
            ("native", "npu-75", 0, -0.75),
        ):
            self.assertAlmostEqual(
                controls.moving(runs, source, arm, column)[0], mean, places=2
            )


if __name__ == "__main__":
    unittest.main()
