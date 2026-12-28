"""Compare centered and temporal sharpening with their respective controls."""

import copy
import json
import sys
import unittest
from pathlib import Path

try:
    import numpy as np
except ImportError:
    np = None

ROOT = Path(__file__).resolve().parents[2]
FOLDER = ROOT / "measurements/evidence/temporal"
if np is not None:
    sys.path.insert(0, str(ROOT / "temporal_bench"))
    try:
        import tracking_levels as levels
    finally:
        sys.path.pop(0)


@unittest.skipIf(np is None, "NumPy required")
class TrackingLevels(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.data = json.loads((FOLDER / "levels-27.json").read_bytes())

    def test_controls(self):
        rows = levels.audit(self.data, FOLDER)
        self.assertEqual(len(rows), 8)
        for (_, mode, arm), values in rows.items():
            with self.subTest(mode=mode, arm=arm):
                self.assertEqual(len(values), 12)
                self.assertTrue(all(v[1] > 0 and v[2] > 0 and v[3] > 0 for v in values))
                if mode == "raw":
                    self.assertTrue(all(v[0] > 0 for v in values))

    def test_axis_and_contrast(self):
        a = dict.fromkeys((*levels.REPORT, "grid2", "grid3"), 0.5)
        b = dict(a, image=0.55, contrast=0.6, grid2=0.55, grid3=0.4)
        for size, grid in zip(levels.models.SIZES, (10, -20), strict=True):
            delta = dict(zip(levels.REPORT, levels.compare(b, a, size), strict=True))
            self.assertAlmostEqual(delta["grid"], grid)
            self.assertAlmostEqual(delta["contrast"], 10)
            self.assertAlmostEqual(delta["image"], 10)

    def test_lost_pair(self):
        data = copy.deepcopy(self.data)
        next(iter(data["clips"].values()))["draws"].popitem()
        with self.assertRaisesRegex(ValueError, "incomplete trials"):
            levels.audit(data, FOLDER)

    def test_swapped_controls(self):
        def change(role, k, v):
            data = copy.deepcopy(self.data)
            case = next(iter(data["clips"].values()))["draws"][role]
            case[k] = v
            with self.subTest(role=role, key=k), self.assertRaises(ValueError):
                levels.audit(data, FOLDER)

        zero = "0" * 64
        for role in ("raw-single_gpu", "rgss-r7_gpu"):
            for k in ("padded", "truth", "labels", "reply"):
                change(role, k, zero)
        change("rgss-r7_npu_reference", "phase", "")
        change("rgss-r7_npu_reference", "reply", zero)
        change("raw-single_npu_reference", "sums", [1.0] * 10)
        change("raw-single_npu_reference", "level", 0)
        change("rgss-r7_npu_reference", "level", 20)
        change("rgss-r7_gpu", "error", [1.0, 2.0, 3.0, 4.0])
        for value in (0, -1, float("inf"), float("nan"), True):
            change("raw-single_gpu", "error", [1, 1, value, 1])

    def test_wrong_reply_stage(self):
        data = copy.deepcopy(self.data)
        key = next(iter(data["clips"]))
        source = json.loads((FOLDER / "tracking-models-27.json").read_bytes())
        for mode in ("raw-single", "rgss-r7"):
            role = mode + "_npu_reference"
            with self.subTest(role=role):
                trial = data["clips"][key]["draws"][role]
                original = trial["reply"]
                trial["reply"] = (
                    source["panels"][key][role]["reply"]
                    if mode == "raw-single"
                    else "0" * 64
                )
                with self.assertRaisesRegex(
                    ValueError, "incorrect NPU sharpening stage"
                ):
                    levels.audit(data, FOLDER)
                trial["reply"] = original


if __name__ == "__main__":
    unittest.main()
