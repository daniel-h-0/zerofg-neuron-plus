"""Check subpixel registration of the extra procedural training banks."""

import sys
import unittest
from pathlib import Path
from unittest.mock import patch

try:
    import numpy as np
except ImportError:
    np = None

SPATIAL = Path(__file__).resolve().parents[2] / "spatial"


@unittest.skipIf(np is None, "needs NumPy")
class Resampling(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with (
            patch.dict(sys.modules),
            patch.object(sys, "path", [str(SPATIAL), *sys.path]),
        ):
            import resample_pairs

            cls.pairs = resample_pairs

    def test_two_views_have_the_same_origin_as_the_target(self):
        # A plane has a known value at every fractional pixel. Different
        # slopes and non-square scaling expose transposes and offset errors.
        y, x = np.indices((172, 176))
        images = (10000 + 67 * x + 167 * y).astype("u2")[None]
        for refilter, phase in ((False, False), (True, False), (True, True)):
            q = np.array([0.36, 0.79], "f4")
            low, high, position, _ = self.pairs.patches(
                images, q, np.random.default_rng(401), 15, refilter, phase=phase
            )
            self.assertEqual(low.shape, (15, 2, 28, 28))
            self.assertEqual(high.shape, (15, 26, 26))
            self.assertTrue(np.all(np.any(position[:, 1] != position[:, 0], axis=1)))
            if phase:
                delta = position[:, 1] - position[:, 0]
                taps = np.array([[-1, -3], [3, -1], [-3, 1], [1, 3]]) / 8
                distance = np.max(np.abs(delta[:, None] - taps), axis=2)
                self.assertLess(distance.min(axis=1).max(), 2e-6)
                self.assertEqual(set(distance.argmin(axis=1)), set(range(4)))
            # The finite window is not an exact first-order interpolator.
            # Bound the aggregate displacement to under 0.1 vertical pixels.
            v, u = np.indices(low.shape[2:])
            for view in range(2):
                dx, dy = position[:, view, :, None, None].transpose(1, 0, 2, 3)
                expect = (
                    high[:, 3:4, 3:4] + 67 * (u - dx) / q[0] + 167 * (v - dy) / q[1]
                )
                self.assertLess(np.abs(low[:, view] - expect).mean(), 16.7)

    def test_constants_and_footprint_bounds(self):
        for refilter, phase in ((False, False), (True, False), (True, True)):
            images = np.full((1, 160, 160), 65535, "u2")
            q = np.full(2, 0.35, "f4")
            rng = np.random.default_rng(77)
            low, high, *_ = self.pairs.patches(images, q, rng, 5, refilter, phase=phase)
            self.assertTrue(np.all(low == 65535) and np.all(high == 65535))
            with self.assertRaisesRegex(ValueError, "too small"):
                self.pairs.patches(images[:, :100], q, rng, 5, refilter, phase=phase)
            with self.assertRaisesRegex(ValueError, "footprint"):
                self.pairs.patches(images, q / 2, rng, 5, refilter, phase=phase)
