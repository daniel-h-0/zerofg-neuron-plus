"""Exercise native cadence, padding and scores without a Cycles installation."""
from collections import Counter
import unittest
from unittest.mock import patch

import turbine as t
import turbine_replay as replay


class TurbineTest(unittest.TestCase):
    def test_layout(self):
        rows = t.layout()
        self.assertEqual(len(rows), 222)
        self.assertEqual([r["id"] for r in rows], list(range(222)))
        totals = Counter()
        for row in rows:
            a, step, gap = row["left"], row["stride"], row["gap"]
            b = row["right"]
            self.assertEqual(a, row["slot"]*step*gap)
            self.assertEqual(b, a + step*gap)
            self.assertLess(b, 24)
            self.assertEqual(row["targets"], list(range(a+step, b, step)))
            self.assertLessEqual(abs(row["elapsed_ns"] * 30 - step*gap * 10**9), 15)
            totals[row["camera"], row["take"]] += gap - 1
        self.assertEqual(totals, {(c, p): 64 for c in t.CAMERAS for p in t.PASSES})

    def test_fixed_canvas(self):
        with self.assertRaises(ValueError):
            t.center(b"")
        with self.assertRaises(ValueError):
            t.frames(".", "edit", "native")
        with self.assertRaises(ValueError):
            t.frames(".", "still", "invalid")
        with patch.multiple(t, W=2, H=2, CANVAS=4, LINES=4):
            black = b"\0\0\0\xff"
            a = bytes(range(16))
            self.assertEqual(t.center(a), black*5 + a[:8] + black*2 + a[8:] + black*5)

    def test_signed_rgb_and_temporal_edges(self):
        with (patch.multiple(t, W=3, H=3, CANVAS=5, LINES=5),
              patch.multiple(replay, TOP=1, LEFT=1)):
            target = t.center(bytes([100, 100, 100, 255])*9)
            image = bytearray(target)
            image[0] = 99
            pixel = 4 * (2*5 + 2)
            image[pixel] += 64
            image[pixel+1] -= 63
            image[pixel+3] = 7
            a, b = replay.measure([image, target], [target, target])
            self.assertEqual(a, dict(outside=1, modified_alpha=1, rgb=127, severe=1,
                                     temporal=127, flicker=1, gradient=508, edges=4))
            self.assertEqual(b, dict(outside=0, modified_alpha=0, rgb=0, severe=0,
                                     temporal=127, flicker=1, gradient=0, edges=0))
            single, = replay.measure([image], [target])
            self.assertEqual((single["temporal"], single["flicker"]), (254, 2))


if __name__ == "__main__":
    unittest.main()
