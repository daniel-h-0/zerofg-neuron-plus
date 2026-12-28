"""Sampling phase, footprint and paired views in the ZeroSR training data."""
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

try:
    import numpy as np
except ImportError:
    np = None

SRC = Path(__file__).resolve().parents[2] / "spatial"
if np is not None:
    with patch.object(sys, "path", [str(SRC), *sys.path]):
        import coverage_pairs
        import patches
        import strokes


@unittest.skipIf(np is None, "needs NumPy")
class Samples(unittest.TestCase):
    def test_near_native_footprints_include_single_axis(self):
        dims = []
        for seed in range(511, 533):
            rng = np.random.default_rng(seed)
            dims.extend(coverage_pairs.footprint(rng, seed, i) for i in range(5))
        self.assertTrue(all(0 < w < 1920 and 0 < h <= 1080 for w, h in dims))
        self.assertTrue(any(h == 1080 for w, h in dims))
        self.assertTrue(any(w < 960 for w, h in dims))
        self.assertTrue(any(1728 < w < 1920 for w, h in dims))

    def test_supersampling_reduces_offset_and_pixels_together(self):
        def render(args, **kwargs):
            self.assertIn("in=4x2", args)
            self.assertIn("pattern=rgss", args)
            self.assertIn("wind=0", args)
            out = Path(args[2])
            (out/"labels.txt").write_text("0 0 0.375 -0.125\n")
            values = np.array([[254, 255, 0, 10], [255, 255, 30, 40]], "u1")
            np.repeat(values[:, :, None], 4, axis=2).tofile(out/"in.rgba")

        with patch.object(patches.subprocess, "run", render):
            pixels, shifts, truth = patches.capture("render", "tex", 5, (1, 1, 2), True, "mix")
        gray = np.array([[[[255]*3, [20]*3]]], "u1")
        np.testing.assert_array_equal(pixels, patches.gray(gray))
        np.testing.assert_array_equal(shifts, [[.1875, -.0625]])
        self.assertIsNone(truth)

    def test_shifted_box(self):
        start = 9
        for q in (.32, .5, .847):
            for shift in (-.375, 0., .375):
                span, weights = patches.areas(start, q, 192, shift)
                self.assertEqual(weights.shape[0], patches.SOURCE)
                np.testing.assert_allclose(weights.sum(1), 1., atol=2e-7)
                self.assertTrue((weights >= 0).all())
                # Fraction of each source footprint on the light side of
                # the reference's black-white boundary at column 30.
                result = weights @ (np.arange(192)[span] >= 30)
                u = start + np.arange(patches.SOURCE)
                np.testing.assert_allclose(result, np.clip(u+1-shift-30*q, 0, 1), atol=2e-6)

    def test_paired_crop(self):
        # Encode the frame and location so we can recover both exactly.
        y, x = np.mgrid[:192, :288]
        truth = (y * 288 + x).astype(np.uint16)[None]
        low = truth[:, ::2, ::2]
        delta = np.array([[.375, -.125]], dtype=np.float32)
        pair, hi, xy, q = patches.sample(np.random.default_rng(3), truth, low, low+1,
                                         delta, 128, 0.)
        np.testing.assert_array_equal(q, [.5, .5])
        a, b = np.divmod(hi[:, patches.RIM, patches.RIM], 288)
        top, left = np.divmod(pair[:, 0, 0, 0], 288)
        pos = np.stack((b-left, a-top), axis=1)*.5 - .25
        np.testing.assert_array_equal(xy[:, 0], pos)
        still = np.array([patches.hud((i+10)/288, (j+10)/192) for i, j in zip(b, a)])
        self.assertTrue(still.any() and not still.all())
        np.testing.assert_array_equal(xy[:, 1], pos + delta*(~still)[:, None])
        np.testing.assert_array_equal(pair[:, 1], pair[:, 0] + (~still)[:, None, None])

    def test_lines_have_registered_and_stationary_examples(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            strokes.make(folder, groups=2, count=25)
            with np.load(folder/"strokes/all.npz") as d:
                low, high, pos = d["low"], d["hi"], d["pos"]
                self.assertEqual(low.shape, (2, 25, 2, 28, 28))
                self.assertEqual(high.shape, (2, 25, 26, 26))
                self.assertEqual(low.dtype, np.uint16)
                still = np.all(pos[:, :, 0] == pos[:, :, 1], axis=-1)
                self.assertTrue(still.any() and not still.all())
                np.testing.assert_array_equal(low[still][:, 0], low[still][:, 1])
                self.assertGreater(np.count_nonzero(low[~still][:, 0] != low[~still][:, 1]), 20)
                np.testing.assert_array_equal(low[0], strokes.group(np.random.default_rng(5104), 25)[0])


if __name__ == "__main__":
    unittest.main()
