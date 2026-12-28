"""Check which picture owns the correction and when motion is comparable."""

import copy
import json
import sys
import tempfile
import unittest
from pathlib import Path

try:
    import numpy as np
except ImportError:
    np = None

ROOT = Path(__file__).resolve().parents[2]
FILES = ROOT / "measurements/evidence/temporal"
if np is not None:
    sys.path.insert(0, str(ROOT / "temporal_bench"))
    try:
        import tracking_holdout as trial
        import tracking_quality as quality
    finally:
        sys.path.pop(0)


@unittest.skipIf(np is None, "NumPy required")
class TrackingMotionTests(unittest.TestCase):
    def test_four_cameras_and_six_sizes(self):
        clips = list(trial.scenarios())
        self.assertEqual(len(clips), 48)
        self.assertEqual(
            len({(i, size, coverage) for i, size, coverage, _ in clips}), 48
        )
        self.assertEqual({idx for *_, idx in clips}, set(range(24)))
        self.assertIn((992, 613), trial.SIZES)
        self.assertEqual(len({seed for _, seed, _ in trial.CAMERAS}), 4)
        for i in range(24):
            for event in trial.EVENTS:
                mapping = trial.mapping(event, i)
                self.assertEqual(mapping[:15], list(range(15)))
                self.assertEqual(len(mapping), 36)
                vote = "".join(
                    str((p - j) % 4) for j, p in enumerate(mapping) if j >= 7
                )
                self.assertEqual(trial.mistakes(vote, mapping), [])
                self.assertEqual(
                    trial.mistakes("0" * 29, mapping),
                    [j for j, p in enumerate(mapping) if p != j],
                )
                self.assertEqual(
                    mapping == list(range(36)), event in ("centered", "clean")
                )
        with self.assertRaises(ValueError):
            trial.mapping("new", 0)

    def test_tracking_separates_change_from_error(self):
        same = ["a" * 64, "0" * 29, [2.0, 4.0, 0.61, 6], 112]
        diff = ["b" * 64, "0" * 29, [1.0, 6.0, 0.59, 6], 112]
        r = [
            {
                "index": 0,
                "event": "clean",
                "covered": True,
                "results": {"a": same, "b": diff},
            }
        ]
        out = quality.compare(r, "clean", "b", "a")
        self.assertEqual((out["image"], out["motion"]), (-50.0, 50.0))
        self.assertAlmostEqual(out["detail"], -2.0)
        self.assertEqual((out["changed"], out["wrong"], out["votes"]), (1, 0, 29))
        with self.assertRaises(ValueError):
            quality.compare(r, "delayed", "b", "centered")


@unittest.skipIf(np is None, "NumPy required")
class HoldoutEvidence(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.data = json.loads((FILES / "tracking-quality-27.json").read_bytes())
        cls.rows = quality.audit(cls.data, FILES)

    def test_all_arrival_schedules_share_the_registered_views(self):
        self.assertEqual(len(self.rows), 192)
        self.assertEqual(sum(len(row["results"]) for row in self.rows), 864)
        for cam in range(4):
            for j in range(cam * 6, cam * 6 + 6):
                for covered in (False, True):
                    rows = [
                        r
                        for r in self.rows
                        if r["index"] == j and r["covered"] == covered
                    ]
                    self.assertEqual(len(rows), 4)
                    self.assertEqual({r["camera"] for r in rows}, {cam})
                    self.assertEqual(len({r["input"]["knots"] for r in rows}), 2)
                    self.assertEqual(len({tuple(r["reference"]) for r in rows}), 1)

    def test_report(self):
        for arm, event, expected in [
            ("gpu", "centered", [-2.953, -2.486, 3.123, 0, 0, 0, 48, 32]),
            ("gpu", "clean", [-6.146, -8.912, 6.151, 1392, 0, 0, 47, 43]),
            ("gpu", "delayed", [-8.34, -22.223, 7.612, 1392, 235, 149, 39, 45]),
            ("gpu", "irregular", [-8.787, -21.225, 8.08, 1392, 426, 291, 39, 43]),
            ("npu", "centered", [-5.133, -6.056, 3.68, 0, 0, 0, 48, 43]),
            ("npu", "clean", [-7.64, -11.721, 6.555, 1392, 0, 0, 48, 47]),
            ("npu", "delayed", [-9.562, -24.147, 7.967, 1392, 235, 149, 40, 47]),
            ("npu", "irregular", [-9.876, -22.811, 8.435, 1392, 426, 291, 40, 44]),
        ]:
            row = quality.compare(self.rows, event, "r7_" + arm, "full")
            keys = (
                "image",
                "motion",
                "detail",
                "votes",
                "before",
                "wrong",
                "image_wins",
                "motion_wins",
            )
            self.assertEqual([round(row[k], 3) for k in keys], expected)
            if event != "centered":
                tracker = quality.compare(self.rows, event, "r7_" + arm, "r6_" + arm)
                self.assertEqual(tracker["changed"], 0)
                self.assertEqual(tracker["wrong"], tracker["before"])
        for arm, coverage, expected in [
            ("gpu", False, [-5.948, -10.776, 1.818, 24, 22]),
            ("gpu", True, [-3.408, -8.055, 1.42, 21, 20]),
            ("npu", False, [-5.283, -10.38, 1.792, 24, 22]),
            ("npu", True, [-2.78, -7.178, 1.142, 21, 18]),
        ]:
            row = quality.compare(self.rows, "clean", "r7_" + arm, "centered", coverage)
            self.assertEqual(row["streams"], 24)
            self.assertEqual(
                [
                    round(row[k], 3)
                    for k in ("image", "motion", "detail", "image_wins", "motion_wins")
                ],
                expected,
            )

    def test_mismatched_returns_and_sampling_are_rejected(self):
        for bad in (
            "control",
            "frame",
            "reply",
            "missing",
            "samples",
            "decision",
            "identical",
            "shape",
            "binary",
        ):
            data = copy.deepcopy(self.data)
            row = next(r for r in data["rows"] if r["event"] == "clean")
            values = row["results"]
            if bad == "control":
                row["reference"][0] = "0" * 64
            elif bad == "frame":
                row["input"]["in.rgba"] = "0" * 64
            elif bad == "reply":
                row["input"]["knots"] = "0" * 64
            elif bad == "missing":
                data["rows"].pop()
            elif bad == "samples":
                values["r7_npu"][3] -= 1
            elif bad == "decision":
                values["r7_npu"][1] = "1" * 29
            elif bad == "identical":
                values["r7_npu"][0] = values["r7_gpu"][0]
                values["r7_npu"][2][0] = 99.0
            elif bad == "shape":
                row["size"][0] += 1
            elif bad == "binary":
                data["files"]["r6"] = data["files"]["r7"]
            with self.assertRaises(ValueError, msg=bad):
                quality.audit(data, FILES)

    def test_collect_order_and_conflicts(self):
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp) / "rows"
            lines = [
                json.dumps(dict(row, files=self.data["files"]))
                for row in self.rows[::-1]
            ]
            p.write_text("\n".join(lines) + "\n")
            parent = FILES / "tracking-27.json"
            self.assertEqual(quality.collect([p], parent), self.data)
            with self.assertRaises(ValueError):
                quality.collect([p, p], parent)
            item = json.loads(lines[-1])
            item["files"]["full"] = "a" * 64
            p.write_text(lines[0] + "\n" + json.dumps(item))
            with self.assertRaises(ValueError):
                quality.collect([p], parent)


if __name__ == "__main__":
    unittest.main()
