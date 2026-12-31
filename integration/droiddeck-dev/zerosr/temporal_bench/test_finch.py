"""Constrain the native trial to its intended shader stages and reproducible controls."""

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
        import finch_control as extra
        import finch_fit as training
        import recurrent_cove as cove
        import recurrent_finch as finch


@unittest.skipIf(np is None, "requires NumPy")
class Finch(unittest.TestCase):
    def test_stages(self):
        pins = finch.profile()
        staged = finch.sources(pins)
        prev = cove.sources(cove.profile())
        phase, frag = finch.flint.base.m.PHASE, finch.flint.base.r.FRAGMENT
        self.assertEqual(
            {k for k in prev if prev[k] != staged[k]},
            {phase, frag, finch.flint.base.QUAD},
        )
        self.assertEqual(
            staged[phase].replace(finch.DECISION, finch.START), prev[phase]
        )
        self.assertIn(finch.project(pins["weights"]), staged[frag])
        before = cove.profile()["shaders"]
        self.assertEqual(
            {k for k, v in pins["shaders"].items() if v != before[k]},
            {"phase", "quad", "any", "show_any"},
        )
        self.assertEqual(set(before), set(pins["shaders"]))
        for x in ([], [[float("nan"), 0]] * 24, [[1.0, 2.0]] * 24):
            with self.assertRaises(ValueError):
                finch.sources({**pins, "weights": {**pins["weights"], "left": x}})
        with self.assertRaises(ValueError):
            finch.sources({**pins, "source": {}})
        for stage in (finch.stage, cove.stage):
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
        self.assertEqual(len(used), 768)

    def test_triplet(self):
        for i in range(0, extra.COUNT, extra.PER_SET):
            event, (_, times, start, _) = extra.schedule("sound", i)
            self.assertEqual(event, "triple")
            self.assertEqual(times[start:], list(range(start + 3, 35)))
        for group, i in (("sound", -1), ("sound", extra.COUNT), ("cross", 0)):
            with self.assertRaises(ValueError):
                extra.schedule(group, i)

    def test_fit_inputs(self):
        with self.assertRaises(ValueError):
            training.fit(np.zeros((8, 4, 290, 290)))
        with self.assertRaises(ValueError):
            training.fit(np.zeros(1))
        with tempfile.TemporaryDirectory() as tmp, self.assertRaises(FileExistsError):
            training.stage(Path(tmp), Path(tmp))
        # A constant error has no high-frequency or temporal energy.
        y = np.arange(12 * 8 * 8, dtype="f4").reshape(1, 12, 8, 8) % 64
        inputs = {
            "raw": np.zeros((*y.shape, 56), "f4"),
            "out": y + 1,
            "target": y,
            "pos": np.zeros((12, 2)),
            "step": np.zeros(2),
        }
        g = training.gram(inputs)
        self.assertEqual(g.shape, (4, 290, 290))
        np.testing.assert_array_equal(g[:, -2, -2], [1, 0, 0, 0])
        np.testing.assert_array_equal(g[:, :288], 0)
        inputs["raw"][..., 0] = float("nan")
        with self.assertRaises(ValueError):
            training.gram(inputs)
