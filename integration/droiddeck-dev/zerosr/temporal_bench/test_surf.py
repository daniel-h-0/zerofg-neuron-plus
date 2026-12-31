"""Constrain the native trial to its two shader stages and reproducible controls."""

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
        import recurrent_surf as surf
        import surf_control as extra


@unittest.skipIf(np is None, "requires NumPy")
class Surf(unittest.TestCase):
    def test_two_shaders(self):
        pins = surf.profile()
        old = surf.swell.sources(surf.swell.profile())
        staged = surf.sources(pins)
        phase, quad = surf.flint.base.m.PHASE, surf.flint.base.QUAD
        self.assertEqual(old.keys(), staged.keys())
        self.assertEqual({k for k in old if old[k] != staged[k]}, {phase, quad})
        self.assertEqual(
            staged[phase]
            .replace(surf.PACE, "")
            .replace(surf.FAST, "")
            .replace(surf.FILTER, surf.OLD_FILTER),
            old[phase],
        )
        with self.assertRaises(ValueError):
            surf.sources({**pins, "source": {}})
        with tempfile.TemporaryDirectory() as temp, self.assertRaises(FileExistsError):
            surf.stage(Path(temp), Path(temp))

    def test_matching_camera_paths(self):
        used = set()
        for group in extra.BANKS:
            for i in range(0, extra.COUNT, 2):
                kind, (scene, offset, at, path) = extra.schedule(group, i)
                other, (camera, clock, start, speed) = extra.schedule(group, i + 1)
                self.assertEqual((other, camera, start), (kind + "-speed", scene, at))
                self.assertEqual(clock, list(range(32)))
                self.assertEqual(clock[:at], offset[:at])
                self.assertGreater(offset[at], clock[at])
                np.testing.assert_array_equal(path, speed)
                if i % extra.PER_SET == 0:
                    self.assertTrue(used.isdisjoint(scene["ids"]))
                    used.update(scene["ids"])
                else:
                    self.assertEqual(scene, extra.schedule(group, i - 2)[1][0])
        self.assertEqual(len(used), 864)

    def test_rotated_velocity_and_new_bursts(self):
        for i in range(extra.COUNT):
            first, second, rotated = [extra.schedule(group, i) for group in extra.BANKS]
            self.assertEqual(first[0], second[0])
            self.assertNotEqual(first[0], rotated[0])
            a, times, at, path = first[1]
            b, slots, arrival, track = second[1]
            c, _, when, _ = rotated[1]
            self.assertEqual((times, at), (slots, arrival))
            self.assertEqual(a["step"], b["step"])
            self.assertEqual(c["step"], [-a["step"][1], a["step"][0]])
            self.assertNotEqual(when, at)
            np.testing.assert_array_equal(path, track)
        for args in (("bad", 0), ("drift", -1), ("repeat", extra.COUNT)):
            with self.assertRaises(ValueError):
                extra.schedule(*args)
