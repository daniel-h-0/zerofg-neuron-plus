"""Frame registration and independent colour and structure checks."""

import hashlib
import importlib.util
import tempfile
import unittest
from pathlib import Path

try:
    import cv2
    import numpy as np
except ImportError:
    cv2 = None


@unittest.skipUnless(cv2 is not None, "requires OpenCV and NumPy")
class Structure(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        path = Path(__file__).resolve().parents[2] / "temporal_bench/structure.py"
        spec = importlib.util.spec_from_file_location("structure", path)
        cls.module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(cls.module)

    def test_constant_luminance_shift_and_chroma(self):
        a = np.full((11, 11, 4), 120, "u1")
        b = a + 12
        score, colour = self.module.frame(a, b)
        c = (0.01 * 255) ** 2
        self.assertAlmostEqual(score, (2 * 120 * 132 + c) / (120**2 + 132**2 + c))
        self.assertEqual(colour, 0)
        b[..., 0] += 20
        self.assertEqual(self.module.frame(a, b)[1], (10**2 + 5**2) / 2)

    def test_inverted_edges_have_negative_structure(self):
        a = np.zeros((26, 43, 4), "u1")
        a[:, ::2] = 255
        self.assertLess(self.module.frame(a, 255 - a)[0], -0.98)

    def test_skip_predecessor_include_drain_and_require_audited_bytes(self):
        with tempfile.TemporaryDirectory() as temp:
            x, y = Path(temp) / "ref", Path(temp) / "cap"
            frames = np.random.default_rng(1226).integers(0, 256, (5, 16, 20, 4), dtype="u1")
            frames.tofile(x)
            shown = frames[2:].copy()
            shown[0] = 0
            shown[..., -1] = 0

            def check(tail):
                tail.tofile(y)
                return self.module.score(
                    x, y, 20, 16, first=3, truth_sha256=hashlib.sha256(frames).hexdigest(),
                    tail_sha256=hashlib.sha256(tail).hexdigest(),
                )

            self.assertEqual(check(shown), {"frames": 2, "ssim": 1.0, "chroma_rms": 0.0})
            shown[-1] = 0
            self.assertLess(check(shown)["ssim"], 0.55)
            with self.assertRaisesRegex(ValueError, "drain"):
                check(shown[:-1])
            with self.assertRaisesRegex(ValueError, "hash mismatch"):
                self.module.score(x, y, 20, 16, first=3, truth_sha256="invalid", tail_sha256="invalid")


if __name__ == "__main__":
    unittest.main()
