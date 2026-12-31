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
        import cove_control as extra
        import recurrent_cove as cove
        import recurrent_reef as reef


@unittest.skipIf(np is None, "requires NumPy")
class Cove(unittest.TestCase):
    def test_stages(self):
        pins = cove.profile()
        staged = cove.sources(pins)
        prev = reef.sources(reef.profile())
        phase, quad = cove.flint.base.m.PHASE, cove.flint.base.QUAD
        self.assertEqual({k for k in prev if prev[k] != staged[k]}, {phase, quad})
        self.assertEqual(staged[phase].replace(cove.GUARD, ""), prev[phase])
        self.assertEqual(
            staged[quad].replace(cove.DETAIL, reef.DETAIL).replace(cove.WEIGHT, ""),
            prev[quad],
        )
        for name in ("any", "show_any"):
            self.assertEqual(pins["shaders"][name], reef.profile()["shaders"][name])
        with self.assertRaises(ValueError):
            cove.sources({**pins, "source": {}})
        for stage in (cove.stage, reef.stage):
            with (
                tempfile.TemporaryDirectory() as tmp,
                self.assertRaises(FileExistsError),
            ):
                stage(Path(tmp), Path(tmp))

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
        self.assertEqual(len(used), 1536)

    def test_triplet(self):
        for i in range(0, extra.COUNT, extra.PER_SET):
            event, (_, times, start, _) = extra.schedule("passage", i)
            self.assertEqual(event, "triple")
            self.assertEqual(times[start:], list(range(start + 3, 35)))
        for group, i in (("passage", -1), ("passage", 128), ("cross", 0)):
            with self.assertRaises(ValueError):
                extra.schedule(group, i)
