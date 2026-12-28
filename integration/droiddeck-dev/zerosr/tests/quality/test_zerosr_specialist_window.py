"""Registration of the two native 1080p Lab 13 specialist replays."""

import io
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
try:
    import numpy as np
except ImportError:
    np = None

if np is not None:
    sys.path[:0] = [str(ROOT / "temporal_bench"), str(ROOT / "spatial")]
    try:
        import specialist_ref as model
        import specialist_window as bench
    finally:
        del sys.path[:2]


@unittest.skipIf(np is None, "needs NumPy")
class SpecialistWindow(unittest.TestCase):
    def test_preserve_folded_phase_and_output_centres(self):
        choices = [
            ("852x480", (1280, 720), (214, 120), (1278, 720), (321, 180)),
            ("640x360", (960, 540), (160, 90), (1280, 720), (320, 180)),
        ]
        for size, large, (x, y), shape, (u, v) in choices:
            window = bench.WINDOWS[size]
            self.assertIn(large, model.RELEASE)
            self.assertEqual(window.input_size, large)
            self.assertEqual(window.output_size, shape)
            self.assertEqual((2 * u, 2 * v), (x * window.side, y * window.side))
            source = np.random.default_rng(37).integers(
                256, size=(window.height, window.width, 4), dtype="u1"
            )
            padded = window.apply(source, extract=False)
            self.assertEqual(padded.shape, (large[1], large[0], 4))
            np.testing.assert_array_equal(padded[y:-y, x:-x], source)
            np.testing.assert_array_equal(padded[y:-y, x - 1], source[:, 0])
            np.testing.assert_array_equal(padded[y - 2, x:-x], source[1, :])
            panel = np.arange(1080 * 1920 * 4, dtype="u1").reshape(1080, 1920, 4)
            got = io.BytesIO()
            self.assertEqual(
                bench.convert(window, io.BytesIO(panel.tobytes()), got, extract=True), 1
            )
            self.assertEqual(got.getvalue(), panel[v:-v, u:-u].tobytes())

    def test_invalid_source_or_plan(self):
        s = bench.WINDOWS["640x360"]
        with self.assertRaises(ValueError):
            bench.Window(642, 360, 4).apply(
                np.zeros((360, 642, 4), "u1"), extract=False
            )
        with self.assertRaises(ValueError):
            s.apply(np.zeros((360, 640, 4), "f"), extract=False)
        for frame in (b"", b"short"):
            with self.assertRaises(ValueError):
                bench.convert(s, io.BytesIO(frame), io.BytesIO())
            with self.assertRaises(ValueError):
                model.replay(
                    ((960, 540), None, None, None), io.BytesIO(frame), io.BytesIO()
                )
        with tempfile.TemporaryDirectory() as tmp:
            for name in ("plan.txt", "quant.txt"):
                (Path(tmp) / name).write_text("wrong model")
            with self.assertRaises(ValueError):
                model.plan(Path(tmp))
