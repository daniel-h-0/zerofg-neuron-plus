"""The camera screenshot comparison must replay without sibling files."""

import base64
import hashlib
import json
import sys
import tempfile
import unittest
import zlib
from pathlib import Path

try:
    import numpy as np
except ImportError:
    np = None

ROOT = Path(__file__).resolve().parents[2]
if np is not None:
    sys.path.insert(0, str(ROOT / "temporal_bench"))
    try:
        import focus_view as focus
    finally:
        sys.path.pop(0)


@unittest.skipIf(np is None, "NumPy required")
class FocusViewer(unittest.TestCase):
    def test_archived_trials_cover_both_modes_and_use_identical_input(self):
        file = ROOT / "measurements/evidence/temporal/focus-27.json"
        log = json.loads(file.read_bytes())
        self.assertEqual(set(log["files"]), set(focus.FILES))
        self.assertEqual(set(log["views"]), {"Canopy", "Sky"})
        for title, _, _, rect, box, field in focus.surface.VIEWS[:2]:
            group = log["views"][title]
            self.assertEqual(set(group), set(focus.MODES))
            single, jitter = group["single"], group["jitter"]
            self.assertEqual(single["source"], jitter["source"])
            self.assertEqual(single["replies"], jitter["replies"])
            self.assertNotEqual(single["labels"], jitter["labels"])
            for row in group.values():
                self.assertEqual(set(row["scores"]), set(focus.LABELS))
                self.assertEqual(set(row["pictures"]), set(focus.LABELS))
                self.assertEqual(row["rect"], list(rect))
                self.assertEqual(row["mark"], focus.surface.location(rect, box))
            scores = jitter["scores"]
            self.assertLess(scores["r8-npu"][field], scores["full"][field])
            self.assertLess(scores["full"][field], scores["first-npu"][field])

    def test_predictors_are_lossless_at_byte_wraps_and_start_of_each_row(self):
        self.assertEqual(set(focus.LABELS), set(focus.PARENT))
        rng = np.random.default_rng(1809)
        images = {}
        for key in focus.LABELS:
            x = rng.integers(0, 256, (8, 19, 29, 3), dtype="u1")
            x[:, :, 5] = 255
            x[:, :, 6] = 0
            x[:, 5] = 255
            images[key] = x
        fields = focus.profile(images, (0, 0, 29, 19), [1, 2, 22, 17])
        decoded = {}
        for name, parent in focus.PARENT.items():
            with self.subTest(route=name):
                item = fields[name]
                buf = zlib.decompress(base64.b64decode(item["code"], validate=True))
                pred = np.frombuffer(buf, "u1").reshape(8, 19, 29, 3).astype("i4")
                if not parent:
                    pred[..., 0] += pred[..., 1]
                    pred[..., 2] += pred[..., 1]
                    pred = pred.cumsum(axis=2)
                else:
                    pred += decoded[parent]
                decoded[name] = pred.astype("u1")
                np.testing.assert_array_equal(decoded[name], images[name])
                self.assertEqual(
                    item["rgb"], hashlib.sha256(images[name].tobytes()).hexdigest()
                )
                for field in ("grid", "fine", "change"):
                    expected = focus.surface.measure(images[name][:, 2:17, 1:22], field)
                    self.assertEqual(item["metrics"][field], expected)

    def test_reject_missing_predictors_mismatched_dimensions_and_alpha(self):
        x = np.zeros((8, 19, 29, 3), dtype="u1")
        for wrong in (
            x[1:],
            x[0],
            x.astype("i2"),
            x[..., :2],
            np.repeat(x[..., :1], 4, axis=3),
        ):
            with self.assertRaises(ValueError):
                focus.encode(wrong, None)
            with self.assertRaises(ValueError):
                focus.encode(x, wrong)
        with self.assertRaises(ValueError):
            focus.profile({"r8-gpu": x}, (0, 0, 29, 19), (1, 2, 22, 17))
        with self.assertRaises(ValueError):
            focus.profile(
                dict.fromkeys(focus.LABELS, x), (0, 0, 19, 29), (1, 2, 17, 17)
            )

    def test_reject_mismatched_route_history_and_frame_hashes_before_decoding(self):
        try:
            import PIL.Image  # noqa: F401
        except ImportError:
            self.skipTest("Pillow required")
        cfg = {
            "source": "input",
            "labels": "order",
            "origin": [0, 0],
            "size": "1280x720",
            "sharp": "0.20",
            "option": "full",
        }
        meta = {
            "cfg": cfg,
            "media": ["x"] * 8,
            "pictures": ["y"] * 8,
            "locked": 16,
            "rotations": [0] * 16,
        }
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            path = root / "jitter-full"
            path.mkdir()
            (path / "15.webp").write_bytes(b"unexpected")

            def test(obj, reason):
                (path / "meta.json").write_text(json.dumps(obj))
                with self.assertRaisesRegex(ValueError, reason):
                    focus.archived(
                        root, "full", "jitter", "input", "order", (0, 0, 12, 10)
                    )

            test(meta, "changed camera picture")
            for name, value in {
                "source": "other",
                "sharp": "0",
                "labels": "changed",
                "option": "any",
                "size": "960x540",
                "origin": [1, 1],
            }.items():
                test({**meta, "cfg": {**cfg, name: value}}, "input, settings")
            for name, value in [
                ("locked", 15),
                ("rotations", [1] + [0] * 15),
                ("media", []),
                ("pictures", ["x"] * 7),
            ]:
                test({**meta, name: value}, "input, settings")

    def test_route_extension_preserves_both_replies_and_all_old_pictures(self):
        file = ROOT / "measurements/evidence/temporal/focus-27.json"
        old = json.loads(file.read_bytes())["views"]
        new = json.loads(file.read_bytes())["views"]
        for group in new.values():
            for row in group.values():
                for name in ("pictures", "replies"):
                    for key in list(row[name]):
                        if key.startswith("trial"):
                            row[name][key.replace("trial", "earlier")] = row[name][key]
                            row[name][key] = "new"
        focus.verify_earlier(old, new)
        for route, key in (
            ("pictures", "earlier-gpu"),
            ("pictures", "first-npu"),
            ("pictures", "matched"),
            ("replies", "earlier"),
            ("replies", "r8"),
            (None, "labels"),
            (None, "source"),
        ):
            row = new["Sky"]["single"]
            item = row[route] if route else row
            save = item[key]
            item[key] = "other"
            with self.assertRaisesRegex(ValueError, "earlier"):
                focus.verify_earlier(old, new)
            item[key] = save
        with self.assertRaisesRegex(ValueError, "both"):
            focus.verify_earlier({"Sky": old["Sky"]}, new)
        del old["Canopy"]["jitter"]["pictures"]["trial-npu"]
        with self.assertRaisesRegex(ValueError, "incomplete"):
            focus.verify_earlier(old, new)

    def test_extended_view_is_opt_in_and_uses_available_predictors(self):
        self.assertEqual(set(focus.ALL_LABELS), set(focus.EXTENDED))
        x = np.zeros((8, 19, 29, 3), dtype="u1")
        images = dict.fromkeys(focus.ALL_LABELS, x)
        rect, mark = (0, 0, 29, 19), (1, 2, 22, 17)
        with self.assertRaisesRegex(ValueError, "incomplete"):
            focus.profile(images, rect, mark)
        rows = focus.profile(images, rect, mark, earlier=True)
        decoded = {None}
        for key, parent in focus.EXTENDED.items():
            self.assertIn(parent, decoded)
            decoded.add(key)
            self.assertEqual(rows[key]["rgb"], focus.digest(x.tobytes()))
        del images["earlier-npu"]
        with self.assertRaisesRegex(ValueError, "incomplete"):
            focus.profile(images, rect, mark, earlier=True)
        self.assertIn('"earlier-npu":"Earlier NPU"', focus.render([], earlier=True))
        self.assertNotIn('"earlier-npu":"Earlier NPU"', focus.render([]))

    def test_self_contained_with_no_script_breakout(self):
        page = focus.render(["</script><img src=bad>"])
        self.assertEqual(page.count("</script>"), 1)
        self.assertIn("default-src 'none'", page)
        self.assertNotIn("/*data*/null", page)
        self.assertNotIn("<img", page)
        self.assertNotIn("fetch(", page)
        self.assertIn("DecompressionStream", page)
        self.assertIn("As reported", page)


if __name__ == "__main__":
    unittest.main()
