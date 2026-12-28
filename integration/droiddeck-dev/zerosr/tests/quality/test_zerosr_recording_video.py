"""Pair the registered video scores, matching each Lab 13 route."""

import copy
import json
import statistics
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BASE = ROOT / "measurements/evidence/temporal"
sys.path.insert(0, str(ROOT / "temporal_bench"))
try:
    import recording_video as report
finally:
    sys.path.pop(0)


def load(stem):
    return json.loads((BASE / f"{stem}-26.json").read_bytes())


def summary(rows, mode, route, control="lab", size=None):
    pairs = list(report.changes(rows, mode, route, control, size))
    columns = list(zip(*(v for _, v in pairs), strict=True))
    return [
        len(pairs),
        *(round(statistics.fmean(c), 2) for c in columns[:5]),
        *(sum(x < 0 for x in c) for c in columns[:2]),
    ]


class RecordedVideo(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.recordings = (BASE / "recordings-26.json").read_bytes()
        cls.manifest = json.loads(cls.recordings)
        cls.scores = load("game-video")
        cls.crop = load("specialist")
        cls.recovery = load("phase-recovery")
        cls.main = report.joined(cls.recordings, cls.scores)
        cls.trimmed = report.cropped(cls.manifest, cls.scores, cls.crop, cls.recovery)

    def test_matched_routes(self):
        self.assertEqual(
            sum(len(v) for c in self.main.values() for v in c.values()), 1056
        )
        for mode, route, expected in [
            ("raw", "gpu", [-1.39, 0.86, 4.34, 2.37, 1.29, 71, 39]),
            ("raw", "npu_reference", [-3.44, -1.22, 5.01, 2.45, 1.45, 87, 58]),
            ("rgss", "gpu", [-6.89, -3.27, 0.94, 0.22, 0.93, 96, 53]),
            ("rgss", "npu_reference", [-7.15, -3.67, 1.29, 0.21, 0.95, 96, 60]),
        ]:
            self.assertEqual(summary(self.main, mode, route), [96, *expected])
        self.assertEqual(
            summary(self.main, "raw", "npu_reference", "full")[:3], [96, -1.31, 1.17]
        )
        self.assertEqual(
            summary(self.main, "raw", "gpu", "c9")[:3], [96, -6.00, -10.23]
        )
        self.assertEqual(summary(self.main, "raw", "gpu", "fsr")[-2:], [96, 96])
        for route in ("gpu", "npu_reference"):
            self.assertEqual(summary(self.main, "rgss", route, "single")[-2:], [42, 29])

    def test_specialists(self):
        self.assertEqual(len(self.trimmed), 60)
        self.assertEqual(
            sum(len(v) for c in self.trimmed.values() for v in c.values()), 684
        )
        for mode, route, exact, double in [
            ("raw", "gpu", [-2.71, 0.33], [1.14, -1.84]),
            ("raw", "npu_reference", [-2.99, -0.76], [-1.37, -3.78]),
            ("rgss", "gpu", [-5.51, -0.50], [-5.64, 0.80]),
            ("rgss", "npu_reference", [-5.97, -0.78], [-6.88, -0.38]),
        ]:
            self.assertEqual(
                summary(self.trimmed, mode, route, size=report.EXACT)[:3], [12, *exact]
            )
            self.assertEqual(
                summary(self.main, mode, route, size="640x360")[:3], [12, *double]
            )
        self.assertEqual(
            summary(self.trimmed, "raw", "full", "general", report.EXACT)[-2:], [0, 5]
        )
        self.assertEqual(
            summary(self.trimmed, "rgss", "full", "general", report.EXACT)[-2:], [11, 7]
        )
        nearby = {k: v for k, v in self.trimmed.items() if k[1] in report.NEAR}
        self.assertEqual(summary(nearby, "raw", "gpu")[-2:], [44, 18])
        for mode, control in [("raw", "general"), ("raw", "single"), ("rgss", "fsr")]:
            with self.assertRaises(ValueError):
                summary(nearby, mode, "gpu", control)

    def test_hardware_agreement_excludes_wrong_phases(self):
        checks = report.agreement(self.manifest, self.scores)
        self.assertEqual(len(checks), 15)
        self.assertNotIn(("c_walk_r1", "rgss"), checks)
        self.assertIn(("c_walk_r1", "raw"), checks)
        maxima = [max(map(abs, c)) for c in zip(*checks.values(), strict=True)]
        self.assertEqual([round(x, 4) for x in maxima[:3]], [0.2510, 0.3959, 0.3475])
        self.assertEqual(maxima[-2:], [6, 117])

    def test_reject_ambiguous_or_mismatched_scores(self):
        for scope, path, value in [
            ("main", ("first",), 13),
            ("main", ("fps",), 60),
            ("main", ("cases", 0, "raw", "gpu", 0), "0" * 64),
            ("main", ("cases", 0, "rgss", "c9", 2), float("nan")),
            ("main", ("agreement", 0, "raw", "wrong"), [14]),
            ("main", ("cases", 1), self.scores["cases"][0]),
            ("crop", ("output",), "1280x720"),
            ("crop", ("binaries", "recovery"), "1" * 64),
            ("crop", ("cases", 0, "rgss", "labels"), "0" * 64),
            ("crop", ("cases", 0, "lab13_wrong"), [5]),
            ("crop", ("cases", 1), self.crop["cases"][0]),
            (
                "crop",
                ("cases", 0, "raw", "scores", "full"),
                self.crop["cases"][0]["raw"]["scores"]["general"],
            ),
        ]:
            with self.subTest(scope=scope, path=path):
                corrupted = d = copy.deepcopy(
                    self.scores if scope == "main" else self.crop
                )
                for k in path[:-1]:
                    d = d[k]
                d[path[-1]] = value
                with self.assertRaises(ValueError):
                    if scope == "main":
                        report.joined(self.recordings, corrupted)
                    else:
                        report.cropped(
                            self.manifest, self.scores, corrupted, self.recovery
                        )


if __name__ == "__main__":
    unittest.main()
