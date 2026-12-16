"""Projection and visibility checks for the host-only roll scorer."""
import math
from pathlib import Path
import struct
from tempfile import TemporaryDirectory
from types import SimpleNamespace
import unittest
from unittest.mock import patch

import numpy as np

if __package__:
    from . import pair, rolls
else:
    import pair
    import rolls


class Rotations(unittest.TestCase):
    def test_arc(self):
        axis = np.array([3., -4., 12.])/13
        a, b, c = axis
        skew = np.array([[0., -c, b], [c, 0., -a], [-b, a, 0.]])
        for angle in (0., .021, .44, -.53, 1.2):
            matrix = np.eye(3) + math.sin(angle)*skew + (1-math.cos(angle))*skew@skew
            for factor in (2, 3, 4):
                step = rolls.fraction(matrix, 1/factor)
                np.testing.assert_allclose(np.linalg.matrix_power(step, factor), matrix, atol=1e-12)
                np.testing.assert_allclose(step @ axis, axis, atol=1e-12)
        for bad, phase in [(np.diag([1., -1., -1.]), .5), (np.eye(3), 2), (np.eye(3)*np.nan, .5)]:
            with self.assertRaises(ValueError):
                rolls.fraction(bad, phase)

    def test_visibility(self):
        self.assertTrue(rolls.inside(np.eye(3), 2, 8, 2).all())
        self.assertFalse(rolls.inside(np.diag([-1., 1., -1.]), 2, 8, 2).any())
        quarter = np.array([[0., 0., 1.], [0., 1., 0.], [-1., 0., 0.]])
        mask = rolls.inside(quarter, 2, 8, 2)
        np.testing.assert_array_equal(mask[0], [1, 1, 1, 0, 0, 0, 0, 0])
        np.testing.assert_array_equal(mask, rolls.inside(quarter.T, 2, 8, 2)[:, ::-1])

    def test_partitions_and_threshold(self):
        ref = np.array([[0, 0, 0, 64, 63, 0, 0, 250]], np.uint8)
        image = np.frombuffer(rolls.rgba(np.zeros_like(ref)), np.uint8).reshape(1, 8, 4)
        self.assertEqual(rolls.metrics(image, ref, np.array([[0, 1, 1, 2, 2, 2, 2, 1]])),
                         [377/8, 2, 125., 4, 381, 3, 750, 1, 0])

    def test_cases_are_repeatable(self):
        fixture = SimpleNamespace(CameraPath=lambda f, s: SimpleNamespace(focal=f, steps=s, views=[]),
                                  step_matrix=lambda *args: np.eye(3))
        for suite, n in rolls.SUITES.items():
            case = rolls.sample(fixture, suite, n-1)
            self.assertEqual(case, rolls.sample(fixture, suite, n-1))
            with self.assertRaises(ValueError):
                rolls.sample(fixture, suite, n)
            with self.assertRaises(ValueError):
                rolls.sample(fixture, suite, -1)

    def test_profiler_guards(self):
        ids = (3, 11)
        data = bytearray(pair.RECORD)
        struct.pack_into("<8I", data, 0, 0x314D535A, pair.W, pair.H, 1, 4, *ids, 0)
        with TemporaryDirectory() as tmp:
            work = Path(tmp)
            def run(args, **kwargs):
                self.assertEqual(args[1], work/"endpoints")
                self.assertNotIn("reference", str(args))
                args[2].write_bytes(struct.pack("<2I", *ids))
                args[3].write_bytes(data)
                args[-1].write_bytes(b"")
            with patch.object(rolls.subprocess, "run", run):
                with self.assertRaisesRegex(ValueError, "short or trailing"):
                    rolls.generate("profile", work, 67, 2, ids)
                with self.assertRaisesRegex(ValueError, "different endpoints"):
                    rolls.generate("profile", work, 67, 2, ids[::-1])
                data[-1] = 1
                with self.assertRaisesRegex(ValueError, "reset"):
                    rolls.generate("profile", work, 67, 2, ids)


if __name__ == "__main__":
    unittest.main()
