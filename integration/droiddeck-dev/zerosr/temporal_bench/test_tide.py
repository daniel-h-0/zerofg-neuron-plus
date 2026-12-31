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
        import recurrent_tide as tide
        import tide_control as extra


@unittest.skipIf(np is None, "requires NumPy")
class Tide(unittest.TestCase):
    def test_shader_scope(self):
        pins = tide.profile()
        prior = tide.coast.profile(True)
        old = tide.coast.sources(prior, recovery_only=True)
        new = tide.sources(pins)
        base = tide.flint.base
        self.assertEqual(
            {name for name in old if new[name] != old[name]}, {base.m.PHASE, base.QUAD}
        )
        phase = new[base.m.PHASE].replace(tide.GAPS, "").replace(tide.ESTIMATE, "")
        self.assertEqual(phase, old[base.m.PHASE])
        self.assertEqual(new[base.QUAD].replace(tide.SAMPLE, ""), old[base.QUAD])
        self.assertIn("!following", tide.GAPS)
        self.assertIn("dot(actual,pace) > 0. || memory.z >= 3.", tide.GAPS)
        self.assertIn("at.x == 8 && chain == 0.", tide.ESTIMATE)
        self.assertIn("chain == 0.", tide.SAMPLE)
        self.assertIn("smoothstep(6.,8.,spacing)", tide.SAMPLE)
        self.assertEqual(
            {k for k, v in pins["shaders"].items() if v != prior["shaders"][k]},
            {"phase", "quad"},
        )
        pins["source"][base.QUAD] = "0" * 64
        with self.assertRaises(ValueError):
            tide.sources(pins)
        with tempfile.TemporaryDirectory() as tmp, self.assertRaises(FileExistsError):
            tide.stage(Path(tmp), None)

    def test_schedules(self):
        seen = set()
        for i in range(extra.COUNT):
            event, (info, offset, start, xy) = extra.schedule(i)
            self.assertEqual(offset[:start], list(range(start)))
            steps = np.diff(offset[start - 1 : start + 7]).tolist()
            self.assertEqual(
                steps,
                [2, 2, 1, 3, 2, 1, 2] if event == "rapid" else [3, 1, 2, 2, 1, 3, 1],
            )
            self.assertEqual(xy.shape, (32, 2))
            seen.update(info["ids"])
        self.assertEqual(len(seen), 12 * extra.COUNT)
        for i in (-1, extra.COUNT):
            with self.assertRaises(ValueError):
                extra.schedule(i)
        for i in (0, 2):
            a, u = extra.scene(i)
            b, v = extra.scene(i + 1)
            self.assertEqual(a, b)
            self.assertEqual(u, [-x for x in v])
