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
        import recurrent_brake as brake
        import recurrent_reef as reef
        import reef_control as extra


@unittest.skipIf(np is None, "requires NumPy")
class Reef(unittest.TestCase):
    def test_stages(self):
        pins = reef.profile()
        staged = reef.sources(pins)
        prev = reef.control.brake_sources()
        original = reef.wake.sources(reef.wake.profile())
        phase, quad = reef.flint.base.m.PHASE, reef.flint.base.QUAD
        self.assertEqual({k for k in original if original[k] != prev[k]}, {quad})
        self.assertEqual({k for k in prev if prev[k] != staged[k]}, {phase, quad})
        self.assertEqual(staged[phase].replace(reef.GUARD, ""), prev[phase])
        self.assertEqual(staged[quad].replace(reef.DETAIL, ""), prev[quad])
        for name in ("any", "show_any"):
            self.assertEqual(pins["shaders"][name], brake.profile()["shaders"][name])
        with self.assertRaises(ValueError):
            reef.sources({**pins, "source": {}})
        for stage in (reef.stage, brake.stage):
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
                else:
                    self.assertEqual(scene, extra.schedule(group, i - 2)[1][0])
        self.assertEqual(len(used), 216)

    def test_triplet(self):
        for i in range(2, extra.COUNT, extra.PER_SET):
            event, (_, times, start, _) = extra.schedule("turn", i)
            self.assertEqual(event, "triple")
            self.assertEqual(times[start:], list(range(start + 3, 35)))
        for group, i in (("turn", -1), ("turn", 108), ("cross", 0)):
            with self.assertRaises(ValueError):
                extra.schedule(group, i)

    def test_area_and_history(self):
        pan = extra.skip.pan
        source = np.arange(24 * 24, dtype="u1").reshape(24, 24)
        for side in (3, 4):
            for covered in (True, False):
                self.assertTrue(
                    np.array_equal(
                        pan.area_sample(
                            source, (24 // side, 24 // side), covered, -1.0, 0.5
                        ),
                        pan.sample(
                            source, side, side if covered else side - 2, -1.0, 0.5
                        ),
                    )
                )
        for covered in (True, False):
            flat = pan.area_sample(
                np.full_like(source, 177), (7, 9), covered, 0.3, -1.0
            )
            self.assertEqual(flat.shape, (9, 7))
            self.assertTrue(np.all(flat == 177))
        with self.assertRaises(ValueError):
            pan.paint(source, 0, 3, True, True, None, None, area=True)
        with tempfile.TemporaryDirectory() as tmp:
            dest = Path(tmp) / "history"
            dest.write_bytes(b"earlier")
            with self.assertRaises(FileExistsError):
                pan.run(Path("replay"), Path(tmp), 3, True, "gpu", history=True)
            self.assertEqual(dest.read_bytes(), b"earlier")
