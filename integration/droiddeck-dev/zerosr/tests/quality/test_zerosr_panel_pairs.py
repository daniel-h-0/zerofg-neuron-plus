"""Game windows using both exact-ratio Zero Lab 13 NPU models."""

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
    import panel_pairs as report
finally:
    sys.path.pop(0)


class SpecialistPairs(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.original = (BASE / "recordings-26.json").read_bytes()
        cls.inset = (BASE / "specialist-26.json").read_bytes()
        cls.data = json.loads((BASE / "panel-26.json").read_bytes())
        report.validate(cls.original, cls.inset, cls.data)

    def summary(self, size, mode, route, control):
        rows = dict(report.changes(self.data, size, mode, route, control))
        self.assertEqual(set(rows), set(json.loads(self.inset)["clips"]))
        columns = list(zip(*rows.values(), strict=True))
        return (
            *(round(statistics.fmean(col), 2) for col in columns[:4]),
            *(sum(x < 0 for x in col) for col in columns[:2]),
        )

    def test_release(self):
        expected = [
            (1.15, -1.83, 2.56, 0.92, 1, 10),
            (-2.83, -11.84, 0.79, 0.23, 12, 12),
            (-5.34, 1.23, 2.54, 2.16, 12, 2),
            (-6.16, -2.86, 1.55, 1.58, 12, 8),
            (-2.70, 0.31, 3.88, 2.33, 12, 5),
            (-0.45, -0.12, 3.14, 1.69, 9, 5),
            (-5.23, 0.31, 0.88, 1.20, 12, 3),
            (-5.49, -0.42, 0.62, 1.04, 12, 3),
        ]
        self.assertEqual(len(self.data["cases"]), 24)
        self.assertEqual(
            [
                self.summary(size, m, route, "release")
                for size in report.SIZES
                for m in report.MODES
                for route in report.OLD
            ],
            expected,
        )

    def test_placement_keeps_the_release_controls(self):
        parent = (BASE / "panel-26.json").read_bytes()
        self.data = json.loads((BASE / "panel-placement-26.json").read_bytes())
        report.validate(self.original, self.inset, self.data, parent=parent)
        self.assertEqual(
            [
                self.summary(size, m, route, "release")
                for size in report.SIZES
                for m in report.MODES
                for route in report.OLD
            ],
            [
                (1.00, -2.28, 2.53, 0.90, 1, 10),
                (-2.98, -12.23, 0.77, 0.23, 12, 12),
                (-5.88, 0.97, 2.69, 2.34, 12, 2),
                (-6.69, -3.11, 1.71, 1.76, 12, 9),
                (-2.84, -0.08, 3.85, 2.32, 12, 6),
                (-0.62, -0.54, 3.13, 1.69, 9, 6),
                (-5.62, 0.35, 0.95, 1.30, 12, 3),
                (-5.89, -0.40, 0.70, 1.15, 12, 3),
            ],
        )
        self.assertEqual(
            self.summary("640x360", "raw", "npu_reference", "full"),
            (1.30, -3.40, 2.73, 1.13, 0, 12),
        )
        self.assertEqual(
            self.summary("640x360", "raw", "gpu", "common"),
            (1.76, 0.81, 2.23, 0.52, 0, 2),
        )
        self.assertEqual(
            self.summary("852x480", "rgss", "gpu", "single"),
            (5.44, 14.55, -2.06, -2.64, 6, 3),
        )

    def test_placement_rejects_changes_to_the_baseline(self):
        parent = (BASE / "panel-26.json").read_bytes()
        data = json.loads((BASE / "panel-placement-26.json").read_bytes())
        with self.assertRaises(ValueError):
            report.validate(self.original, self.inset, data)
        with self.assertRaises(ValueError):
            report.validate(self.original, self.inset, data, parent=parent + b" ")
        for key in ("release", "npu_reference", "padded", "full", "npu13"):
            broken = copy.deepcopy(data)
            block = broken["cases"][0]["rgss"]
            if key == "release":
                broken["binaries"][key] = "1" * 64
            elif key == "npu_reference":
                block["replies"][key] = "2" * 64
            elif key == "padded":
                block[key] = "3" * 64
            else:
                block["scores"][key][0] *= 0.9
            with self.subTest(key=key), self.assertRaises(ValueError):
                report.validate(self.original, self.inset, broken, parent=parent)

    def test_controls(self):
        self.assertEqual(
            self.summary("852x480", "rgss", "npu_reference", "single"),
            (5.36, 13.01, -2.26, -2.88, 6, 3),
        )
        self.assertEqual(
            self.summary("640x360", "rgss", "gpu", "single"),
            (-10.12, -3.26, 5.22, 5.43, 12, 7),
        )
        self.assertEqual(
            [
                self.summary(size, m, r, "common")
                for size in report.SIZES
                for m in report.MODES
                for r in report.OLD
            ],
            [
                (1.80, 0.94, 2.21, 0.50, 0, 1),
                (-2.31, -12.58, -1.18, -1.50, 10, 12),
                (0.73, 1.52, 1.48, 0.64, 1, 1),
                (-0.64, -3.90, -0.09, -0.34, 8, 12),
                (-3.91, 2.02, 4.49, 2.89, 12, 1),
                (0.34, 1.23, 2.59, 1.11, 7, 4),
                (-0.56, 2.28, 2.26, 1.36, 12, 0),
                (-0.06, 1.08, 1.40, 0.67, 9, 1),
            ],
        )
        with self.assertRaises(ValueError):
            list(report.changes(self.data, "852x480", "raw", "gpu", "single"))

    def test_margin_sensitivity(self):
        for size in report.SIZES:
            for m in report.MODES:
                for route in report.OLD:
                    rows = list(report.changes(self.data, size, m, route, "release"))
                    for i in (0, 1):
                        self.assertLess(
                            abs(statistics.fmean(x[i] - x[i + 6] for _, x in rows)),
                            0.13,
                        )

    def test_reject_incomplete_or_mixed_pairs(self):
        def check(fix):
            trial = copy.deepcopy(self.data)
            case = trial["cases"][0]["rgss"]
            fix(trial, case)
            with self.assertRaises(ValueError):
                report.validate(self.original, self.inset, trial)

        check(lambda data, _: data["cases"].pop())
        check(lambda data, _: data["cases"].append(data["cases"][1]))
        check(lambda data, _: data.update(specialist=data["recordings"]))
        check(lambda _, row: row.update(locked=row["locked"] - 1))
        check(lambda _, row: row.update(input=row["padded"]))
        check(lambda _, row: row.update(corrected=0))
        check(lambda _, row: row.update(interior=0))
        check(
            lambda _, row: row["replies"].update(
                same_npu=row["replies"]["npu_reference"]
            )
        )
        check(lambda _, row: row["scores"].pop("same_gpu"))
        check(lambda _, row: row["scores"]["gpu"].__setitem__(7, float("nan")))
        check(lambda _, row: row["scores"]["gpu"].__setitem__(13, -1))
        check(
            lambda _, row: row["scores"]["full"].__setitem__(
                14, row["scores"]["full"][6]
            )
        )


if __name__ == "__main__":
    unittest.main()
