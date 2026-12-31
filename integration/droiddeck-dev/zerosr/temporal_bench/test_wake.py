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
        import recurrent_wake as wake
        import wake_control as extra


@unittest.skipIf(np is None, "requires NumPy")
class Wake(unittest.TestCase):
    def test_two_shaders(self):
        pins = wake.profile()
        old = wake.surf.sources(wake.surf.profile())
        staged = wake.sources(pins)
        phase, quad = wake.flint.base.m.PHASE, wake.flint.base.QUAD
        self.assertEqual(old.keys(), staged.keys())
        self.assertEqual({k for k in old if old[k] != staged[k]}, {phase, quad})
        self.assertEqual(
            staged[phase]
            .replace(wake.ONSET, "")
            .replace(wake.RECOVERY, wake.surf.FAST),
            old[phase],
        )
        self.assertEqual(
            staged[quad].replace(
                "\n" + wake.DETAIL.rstrip(),
                "        travel.xy = mix(travel.xy, avg, gate);",
            ),
            old[quad],
        )
        with self.assertRaises(ValueError):
            wake.sources({**pins, "source": {}})
        with tempfile.TemporaryDirectory() as temp, self.assertRaises(FileExistsError):
            wake.stage(Path(temp), Path(temp))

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
        self.assertEqual(len(used), 576)

    def test_same_schedule_on_unused_tiles(self):
        previous = extra.previous
        used = {
            v
            for g in previous.BANKS
            for i in range(0, previous.COUNT, previous.PER_SET)
            for v in previous.schedule(g, i)[1][0]["ids"]
        }
        for g, parent in zip(extra.BANKS, extra.PARENTS, strict=True):
            for i in range(extra.COUNT):
                event, (scene, clock, at, path) = extra.schedule(g, i)
                prior, (ref, slots, start, track) = previous.schedule(parent, i)
                self.assertTrue(used.isdisjoint(scene["ids"]))
                self.assertEqual((event, clock, at), (prior, slots, start))
                self.assertEqual(scene, {**ref, "ids": scene["ids"]})
                np.testing.assert_array_equal(path, track)
        for args in (("bad", 0), ("advance", -1), ("rotate", extra.COUNT)):
            with self.assertRaises(ValueError):
                extra.schedule(*args)

    def test_fixed_footprint(self):
        pan = extra.skip.pan
        sheet = np.random.default_rng(43).integers(0, 256, (30, 42), dtype="u1")
        for dx, dy in pan.OFFSETS:
            for offset in (-2.0, 0.0, 1.5):
                x, y = 3 * dx + offset, 3 * dy - offset
                np.testing.assert_array_equal(
                    pan.sharp_sample(sheet, (14, 10), x, y),
                    pan.sample(sheet, 3, 1, x, y),
                )
        ramp = np.tile(np.arange(42, dtype="u1") * 4, (30, 1))
        for w, h in ((12, 8), (16, 12)):
            expected = np.rint(((np.arange(w) + 0.5) * 42 / w - 0.5) * 4).astype("u1")
            np.testing.assert_array_equal(
                pan.sharp_sample(ramp, (w, h), 0, 0), np.tile(expected, (h, 1))
            )
        with self.assertRaises(ValueError):
            pan.paint(sheet, 4, 3, True, True, None, None, input_size=(14, 10))
