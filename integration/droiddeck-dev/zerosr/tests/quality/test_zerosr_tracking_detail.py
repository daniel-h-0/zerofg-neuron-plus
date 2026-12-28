"""Check the one-pixel diagnostic against exact patterns and the two-pixel archive."""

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
FILES = ROOT / "measurements/evidence/temporal"
if np is not None:
    sys.path.insert(0, str(ROOT / "temporal_bench"))
    try:
        import tracking_detail as detail
    finally:
        sys.path.pop(0)


@unittest.skipIf(np is None, "NumPy required")
class FineTests(unittest.TestCase):
    def test_period_two_is_invisible_to_two_pixel_neighbors(self):
        y, x = np.indices((48, 48))
        checker = 1.0 - 2.0 * ((y + x) % 2)
        np.testing.assert_array_equal(detail.fine(checker, 2)[2:-2, 2:-2], 0.0)
        np.testing.assert_array_equal(
            detail.fine(checker, 1)[1:-1, 1:-1], 2.0 * checker[1:-1, 1:-1]
        )
        for period in (2, 3):
            blocks = detail.tiles(checker).reshape(-1, 12, 12)
            self.assertEqual(
                detail.lattice(blocks, period), blocks.size if period == 2 else 0
            )

    def test_linear_errors_are_not_grids(self):
        y, x = np.indices((12, 12))
        ramp = (15.0 + 0.5 * x - 0.25 * y)[None]
        self.assertEqual(detail.lattice(ramp, 2), 0.0)
        self.assertEqual(detail.lattice(ramp, 3), 0.0)
        for signature in (y % 3 - 1, x % 3 - 1, (x + y) % 3 - 1):
            self.assertEqual(detail.lattice(ramp + signature, 3), 96)
            self.assertEqual(detail.lattice(ramp + signature, 2), 0.0)
        with self.assertRaises(ValueError):
            detail.lattice(ramp, 4)

    def test_quiet_selection_includes_halo_and_uses_only_truth(self):
        for w in (1278, 1280):
            truth = np.full((720, w), 80.0, dtype=np.float32)
            mask = detail.quiet_tiles(truth)
            self.assertEqual(mask.shape, (59, 106))
            self.assertTrue(mask.all())
            l = (w - 106 * 12) // 2
            truth[4, l - 2] = 92
            self.assertTrue(detail.quiet_tiles(truth).all())
            truth[4, l - 2] = 93
            mask = detail.quiet_tiles(truth)
            self.assertFalse(mask[0, 0])
            self.assertEqual(int(mask.sum()), 59 * 106 - 1)
            truth[4, l - 2] = 80
            truth[4, l - 3] = 110
            self.assertTrue(detail.quiet_tiles(truth).all())

    def test_reference_and_predecessor_are_subtracted(self):
        y, x = np.indices((40, 40))
        truth = (128.0 + 2 * (x % 2) + y % 3).astype("f4")
        mask = detail.quiet_tiles(truth)
        args = (detail.fine(truth, 1), detail.fine(truth, 2), mask, mask)
        error, fields = detail.sample(truth, truth, *args, None)
        np.testing.assert_array_equal(error, 0.0)
        np.testing.assert_array_equal(fields, 0.0)
        shifted = truth + np.where(x % 2, 2.0, -2.0)
        error, first = detail.sample(truth, shifted, *args, None)
        _, second = detail.sample(truth, shifted, *args, error)
        _, end = detail.sample(truth, truth, *args, error)
        self.assertEqual(first, second)
        self.assertEqual(first[-1], 0.0)
        self.assertEqual(end[-1], mask.sum() * 144 * 4)
        self.assertEqual(first[-3], end[-1])
        self.assertEqual(first[-2], 0.0)

    def test_aligned_and_orthogonal_response(self):
        truth = np.arange(16, dtype="f4").reshape(4, 4)
        e = detail.energy(truth)
        row = {
            "fine": e,
            "wide": e,
            "quiet": 1,
            "pairs": 1,
            "routes": {"test": [e, e, e, e, e, 0.0, 0.0, 0.0, 0.0, 0.0]},
        }
        case = {"size": "640x360", "rgss": {"corrected": 16}}
        scores = detail.reduce_stats(case, row, "test")
        self.assertEqual(scores["contrast"], 2.0)
        self.assertEqual(scores["other"], 0.0)
        row["routes"]["test"][2] = 0.0
        scores = detail.reduce_stats(case, row, "test")
        self.assertEqual(scores["other"], scores["fine"])
        self.assertEqual(scores["contrast"], 1.0)
        row["routes"]["test"][2] = 2 * e
        with self.assertRaises(ValueError):
            detail.reduce_stats(case, row, "test")


@unittest.skipIf(np is None, "NumPy required")
class ReferenceTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.data = json.loads((FILES / "tracking-detail-27.json").read_bytes())
        cls.scores = detail.audit(cls.data, FILES)

    def test_all_routes_are_registered(self):
        self.assertEqual(len(self.scores), 24)
        self.assertTrue(all(len(v) == 23 for v in self.scores.values()))
        self.assertEqual(
            [sum(v[k] for v in self.data["rows"].values()) for k in ("quiet", "pairs")],
            [1986624, 1865248],
        )

    def test_fine_response_is_distinct_from_wide_contrast(self):
        release = detail.averages(self.scores, "640x360", "raw-full")
        gpu = detail.averages(self.scores, "640x360", "raw-single_gpu")
        self.assertGreater(gpu["wide"], release["wide"])
        self.assertLess(gpu["contrast"], release["contrast"])
        self.assertLess(gpu["other"], release["other"])
        for size, role, expected in (
            (
                "640x360",
                "raw-full",
                (0.2990, 0.5403, 5.5226, 2.7962, 0.8272, 0.1244, 0.2231, 1.0491),
            ),
            (
                "640x360",
                "rgss-r7_gpu",
                (0.3429, 0.6264, 5.1923, 2.7413, 0.8369, 0.1183, 0.2277, 1.0745),
            ),
            (
                "852x480",
                "rgss-full",
                (0.4373, 0.7298, 4.8012, 2.8308, 0.8374, 0.1170, 0.2151, 1.0156),
            ),
            (
                "852x480",
                "rgss-r7_npu_reference",
                (0.5092, 0.7712, 4.6084, 3.1818, 0.8005, 0.1130, 0.2071, 0.9770),
            ),
        ):
            summary = detail.averages(self.scores, size, role)
            fields = (
                "contrast",
                "wide",
                "fine",
                "other",
                "grain",
                "grid2",
                "grid3",
                "change",
            )
            np.testing.assert_allclose(
                [summary[k] for k in fields], expected, atol=0.0000501, rtol=0
            )
        for size in detail.models.SIZES:
            full = detail.averages(self.scores, size, "rgss-full")
            for route in ("rgss-r7_gpu", "rgss-r7_npu_reference"):
                trial = detail.averages(self.scores, size, route)
                for k in ("fine", "grid2", "grid3", "grain", "change"):
                    self.assertLess(trial[k], full[k])
                self.assertGreater(trial["other"], full["other"])

    def test_unpaired_and_invalid_statistics_are_rejected(self):
        for field in ("models", "rows", "pairs", "quiet", "routes", "error", "wide"):
            data = copy.deepcopy(self.data)
            row = next(iter(data["rows"].values()))
            if field == "models":
                data[field] = "f" * 64
            elif field == "rows":
                data[field].popitem()
            elif field in ("pairs", "quiet"):
                row[field] = 0
            elif field == "routes":
                row[field].popitem()
            elif field == "wide":
                row[field] *= 2
            else:
                row["routes"]["raw-full"][0] += 1e7
            with self.subTest(field=field), self.assertRaises(ValueError):
                detail.audit(data, FILES)


if __name__ == "__main__":
    unittest.main()
