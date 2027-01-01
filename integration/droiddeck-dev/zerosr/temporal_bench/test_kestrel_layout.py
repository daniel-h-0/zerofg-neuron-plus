"""Verify the Kestrel render targets independently of the motion decisions."""

import sys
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
        import kestrel_layout as layout
        import recurrent_lark as lark


@unittest.skipIf(np is None, "requires NumPy")
class KestrelLayout(unittest.TestCase):
    def test_banks(self):
        stock = (HERE.parent / "compositor/jsr_acc.h").read_text()
        before = lark.sources(lark.profile())["jsr_acc.h"]
        actual = layout.layout(before)
        self.assertEqual(actual, layout.layout(stock, slots=7))
        self.assertEqual(actual.count("ACC_SET(&t->tally[b]"), 1)
        self.assertEqual(actual.count("m->tally[0], t->tally[b]"), 1)
        self.assertIn("phase[b], 12, 1", actual)
        self.assertIn("t->f.tally, 16, 10,", actual)
        self.assertIn("+ 2u * ACC_LEVELS + 3u + 2u * 8u;", actual)
        self.assertIn("&m->phase[b], &m->fine, &m->raw[!b], &m->raw[b]", actual)
        for bad in (actual, stock, before + before, before.replace("2u * 8u", "17u")):
            with self.assertRaises(ValueError):
                layout.layout(bad)

    def test_coordinates(self):
        src = layout.compose("int observe(bool camera) { return -1; }")
        self.assertIn("n / vec2(16, 9)", src)
        self.assertIn("at.y == 9", src)
        self.assertEqual(src.count("observe(at.x == 0)"), 1)
        phase = layout.phase_coordinates(
            lark.sources(lark.profile())["jsr_acc_phase.frag"]
        )
        self.assertIn(" / 10. : 8.5 / 10.);", phase)
        for i in range(40):
            row = i // 8
            y = 2 * row + 1 if i < 32 else 8.5
            self.assertAlmostEqual((y / 9) * 9, (y / 10) * 10)
            self.assertLessEqual(y, 8.5)
