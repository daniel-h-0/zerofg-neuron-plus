"""Exercise the camera and cadence changes without an Android device."""

import json
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

try:
    import numpy as np
except ImportError:
    np = None

HERE = Path(__file__).resolve().parent
if np is not None:
    with patch.object(sys, "path", [str(HERE), *sys.path]):
        import recurrent_coast as coast
        import recurrent_exchange as exchange
        import recurrent_spacing as spacing


@unittest.skipIf(np is None, "requires NumPy")
class Coast(unittest.TestCase):
    def test_separate_recovery(self):
        pins = coast.profile(True)
        before = json.loads(coast.flint.RECORD.read_bytes())
        old = coast.flint.sources(before)
        new = coast.sources(pins, recovery_only=True)
        self.assertEqual(
            {k for k in old if new[k] != old[k]}, {coast.flint.base.m.PHASE}
        )
        self.assertEqual(
            {k for k in pins["shaders"] if pins["shaders"][k] != before["shaders"][k]},
            {"phase"},
        )
        self.assertEqual(pins["shaders"]["phase"], coast.profile()["shaders"]["phase"])
        with self.assertRaises(ValueError):
            coast.sources(pins)
        with self.assertRaises(ValueError):
            coast.sources(coast.profile(), recovery_only=True)

    def test_shader_scope(self):
        pins = json.loads(coast.RECORD.read_bytes())
        before = json.loads(coast.flint.RECORD.read_bytes())
        old = coast.flint.sources(before)
        new = coast.sources(pins)
        base = coast.flint.base
        self.assertEqual(
            {k for k in old if new[k] != old[k]}, {base.QUAD, base.m.PHASE}
        )
        self.assertEqual(new[base.QUAD].replace("\n" + coast.ALIGN, ""), old[base.QUAD])
        self.assertEqual(new[base.m.PHASE].count("matchCost("), 3)
        self.assertIn("smoothstep(3.,6.,spacing)", coast.ALIGN)
        self.assertIn("pc.cfg.w > .5", coast.ALIGN)
        self.assertIn("if (max(a,b) > .25)", coast.RELEASE)
        self.assertIn("track.y > 1.5 && track.y < 2.5", new[base.m.PHASE])
        for mode in ("any", "show_any"):
            self.assertEqual(before["shaders"][mode], pins["shaders"][mode])
        pins["source"][base.QUAD] = "0" * 64
        with self.assertRaises(ValueError):
            coast.sources(pins)
        with tempfile.TemporaryDirectory() as d, self.assertRaises(FileExistsError):
            coast.stage(Path(d), None)

    def test_release_pairs(self):
        for i in range(exchange.COUNT):
            name, (info, pictures, start, xy) = exchange.schedule(i)
            self.assertEqual(len(set(info["ids"])), 12)
            self.assertEqual(xy.shape, (32, 2))
            expected = list(range(32))
            for f, skip in zip([start, start + 4], exchange.EVENTS[name], strict=True):
                self.assertEqual(pictures[f : f + 2], [pictures[f - 1]] * 2)
                self.assertEqual(pictures[f + 2] - pictures[f + 1], 1 + skip)
            self.assertEqual(pictures[:start], expected[:start])
            self.assertEqual(pictures[-1], 27 + sum(exchange.EVENTS[name]))
        for i in [-1, exchange.COUNT]:
            with self.assertRaises(ValueError):
                exchange.schedule(i)

    def test_spacing_reuses_patches(self):
        for i in range(0, spacing.COUNT, 4):
            a, b, c, d = [spacing.scene(i + j) for j in range(4)]
            self.assertEqual(a["step"], [-x for x in b["step"]])
            self.assertEqual(
                [r["covered"] for r in (a, b, c, d)], [False, False, True, True]
            )
            self.assertTrue(all(x["ids"] == a["ids"] for x in (b, c, d)))
            self.assertEqual(np.prod(a["size"]), len(a["ids"]) * 64**2)
            w, h = a["size"]
            self.assertTrue(3 < min(w / 128, h / 80) < 6)
