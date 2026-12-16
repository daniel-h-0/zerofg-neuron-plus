"""Lossless example packaging, matched positions and explicit inconclusive cases."""
import base64
import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch
import zlib

import numpy as np

if __package__:
    from . import inspect_midpoints as view
else:
    import inspect_midpoints as view


class Gallery(unittest.TestCase):
    def test_same_score_different_positions(self):
        source = np.zeros((3, 104, 216, 4), np.uint8)
        a, b = source[1].copy(), source[1].copy()
        a[0, 0, 0] = b[-1, -1, 0] = 222
        case = view.item("Moved", "Pair", 66, source, a, b)
        self.assertEqual(case["points"], {"gain": [48, 48], "loss": [168, 56], "error": [168, 56]})
        self.assertEqual(case["stats"]["saved"], case["stats"]["spent"])

    def test_no_invented_gain(self):
        z = np.zeros((96, 96, 3), np.uint8)
        self.assertEqual(view.spots(z, z, z), {})
        self.assertEqual(view.spots(z, z, z+1), {"error": [48, 48]})
        self.assertNotIn("loss", view.spots(z+1, z, z))

    def test_round_trip_and_escaping(self):
        images = np.random.default_rng(701).integers(0, 256, (5, 96, 128, 4), dtype=np.uint8)
        title = "</script><script>unexpected()</script>"
        record = view.item(title, "local", 66, images[:3], images[3], images[4])
        with TemporaryDirectory() as tmp:
            path = Path(tmp)/"test.html"
            view.save(path, [record])
            with self.assertRaises(FileExistsError):
                view.save(path, [record])
            page = path.read_text(encoding="utf-8")
        self.assertNotIn(title, page)
        head, tail = Path(view.__file__).with_name("midpoints.html").read_text(encoding="utf-8").split("/*PAIRS*/[]")
        self.assertTrue(page.startswith(head) and page.endswith(tail))
        restored, = json.loads(page[len(head):-len(tail)])
        self.assertEqual(restored["title"], title)
        data = zlib.decompress(base64.b64decode(restored["rgb"]))
        raw = np.frombuffer(data, np.uint8).reshape(5, 96, 128, 3).copy()
        for i, j in ((1, 0), (2, 1), (3, 0), (4, 0)):
            raw[i] += raw[j]
        np.testing.assert_array_equal(raw, images[[1, 3, 4, 0, 2], :, :, :3])

    def test_different_replay_rejected(self):
        source = np.zeros((3, 96, 96, 4), np.uint8)
        row = {12: dict(abs="1", sq="1", large="0", changed="0")}
        with self.assertRaisesRegex(ValueError, "different image score"):
            view.item("local", "", 66, source, source[0], source[2], (12, [row, row]))

    def test_only_traced_pairs_in_requested_order(self):
        clip = np.zeros((5, 96, 96, 4), np.uint8)
        settings = dict(candidate=66, renderer="first")
        row = dict(abs="0", sq="0", large="0", changed="0")
        side = {0: row, 2: row}
        bundle = settings, clip, [side, side]
        with patch.object(view.audit, "checked_window", return_value=bundle), \
             patch.object(view.clip_quality, "render", return_value=clip[0:1, None]) as render, \
             patch.object(view, "digest", return_value="first") as digest:
            for invalid in ([], [(0, "A"), (0, "B")], [(1, "hidden")], [(4, "last")]):
                with self.assertRaises(ValueError):
                    view.checked(None, None, None, invalid)
            render.assert_not_called()
            items = view.checked(None, None, None, [(2, "B"), (0, "A")])
            self.assertEqual([r["title"] for r in items], ["B", "A"])
            self.assertIn("hidden 3", items[0]["note"])
            self.assertEqual([args.args[2] for args in render.call_args_list], [65, 66, 65, 66])
            digest.return_value = "another build"
            with self.assertRaisesRegex(ValueError, "renderer"):
                view.checked(None, None, None, [(0, "A")])
