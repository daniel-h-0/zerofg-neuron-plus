"""Offline checks for the single-file gallery used from a remote editor."""

import base64
import io
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

try:
    import numpy as np
except ImportError:
    np = None

try:
    from PIL import Image, features
except ImportError:
    Image = None

if np is not None:
    sys.path.insert(
        0,
        str(
            Path(__file__).resolve().parents[2] / "temporal_bench"
        ),
    )
    try:
        import surface_view as view
    finally:
        sys.path.pop(0)


@unittest.skipIf(np is None, "NumPy required")
class SurfaceView(unittest.TestCase):
    def test_full_and_compact_mark_the_same_pixels(self):
        for name, _, _, rect, box, _ in view.VIEWS:
            for window in (rect, view.COMPACT.get(name, rect)):
                mark = view.location(window, box)
                self.assertEqual(
                    tuple(p + window[i % 2] for i, p in enumerate(mark)), box
                )
        for invalid in ((0, 0, 1, 1), (1, 1, 1, 2), (1, 1, 6, 8)):
            with self.assertRaises(ValueError):
                view.location((1, 1, 5, 6), invalid)

    def test_readings_use_image_pixels_and_exclude_the_wrap(self):
        y, x = np.mgrid[:14, :14]
        planes = np.broadcast_to((3 * x + 2 * y)[None, ..., None], (8, 14, 14, 3))
        for field in ("grid", "fine"):
            self.assertEqual(view.measure(planes, field), [0.0] * 9)
        repeated = planes + 8 * (x % 3 == 0)[None, ..., None]
        # The three column residuals are 4, -2 and -2.
        for field in ("grid", "fine"):
            np.testing.assert_allclose(
                view.measure(repeated, field), np.sqrt(8), atol=1e-6
            )
        moving = planes + np.arange(8)[:, None, None, None] * 3
        self.assertEqual(view.measure(moving, "change"), [3.0, None, *([3.0] * 7)])
        moving[-1] += 6
        values = view.measure(moving, "change")
        self.assertAlmostEqual(values[0], ((6 * 3**2 + 9**2) / 7) ** 0.5, places=5)
        self.assertEqual(values[-1], 9)

    def test_only_history_uses_candidate_images(self):
        routes = view.routes()
        self.assertEqual(len(routes), 16)
        self.assertNotIn("single-r6-gpu", routes)
        self.assertNotIn("single-r5-gpu", routes)
        self.assertEqual(routes["single-full"], "Lab 13 Full · single")
        self.assertEqual(routes["jitter-npu"], "First NPU · jitter")
        self.assertEqual(routes["jitter-r5-npu"], "R5 NPU · jitter")
        self.assertEqual(routes["jitter-r6-npu"], "R6 NPU · jitter")
        seen = []

        def read(folder, rect):
            seen.append(folder)
            return np.zeros((8, rect[3], rect[2], 3), dtype=np.uint8)

        old, candidate, revised = Path("first"), Path("trial"), Path("new")
        with (
            patch.object(view, "read", read),
            patch.object(view, "strip", return_value=""),
        ):
            pages = view.generate(old, candidate, revised=revised, compact=True)
        self.assertEqual(len(pages), 4)
        self.assertEqual(len(seen) * 8, 512)
        for page in pages:
            self.assertEqual(set(page["profiles"]), set(routes))
            for key in routes:
                root = {"r5": candidate, "r6": revised}.get(key.split("-")[1], old)
                self.assertIn(root / page["clip"] / page["size"] / key, seen)

    def test_no_remote_assets_or_accidental_script_breakout(self):
        html = view.render(["</script><img src=x>"])
        self.assertIn("default-src 'none'; img-src data:", html)
        self.assertIn("image.src='data:image/webp;base64,'", html)
        self.assertIn('"origin":""', html)
        self.assertNotIn("/*replays*/null", html)
        self.assertNotIn("<img src=x>", html)
        self.assertEqual(html.count("</script>"), 1)
        origin = "https://laptop-2.example.ts.net:9443"
        self.assertIn('"origin":"' + origin + '"', view.render([], origin + "/"))
        for url in (
            "http://laptop.example.ts.net",
            "https://host.invalid",
            "https://user@laptop.example.ts.net",
            "https://host.invalid\\laptop.example.ts.net",
            origin + "/folder",
            origin + "?query",
            origin + "#view",
            origin + "9",
        ):
            with self.subTest(url=url), self.assertRaises(ValueError):
                view.render([], url)

    @unittest.skipUnless(Image and features.check("webp"), "Pillow with WebP required")
    def test_strip_preserves_colour_order_and_fails_on_missing_inputs(self):
        rgb = np.random.default_rng(42).integers(0, 256, (8, 17, 33, 3), dtype="u1")
        encoded = base64.b64decode(view.strip(rgb), validate=True)
        with Image.open(io.BytesIO(encoded)) as decoded:
            self.assertEqual(decoded.size, (33, 136))
            np.testing.assert_array_equal(np.asarray(decoded).reshape(rgb.shape), rgb)
        for bad in (rgb[:7], rgb[..., :2], rgb.astype("f4")):
            with self.assertRaises(ValueError):
                view.strip(bad)
        with tempfile.TemporaryDirectory() as folder:
            src = Path(folder)
            with self.assertRaises(FileNotFoundError):
                list(view.read(src, (0, 0, 10, 10)))
            Image.fromarray(rgb[0]).save(src / "15.webp")
            with self.assertRaises(ValueError):
                list(view.read(src, (0, 0, 10, 10)))
            with self.assertRaises(ValueError):
                list(view.read(src, (1919, 0, 10, 10)))
