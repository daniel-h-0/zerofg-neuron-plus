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
        import recurrent_swell as swell
        import swell_control as extra


@unittest.skipIf(np is None, "requires NumPy")
class Swell(unittest.TestCase):
    def test_shader_scope(self):
        pins = swell.profile()
        prior = swell.tide.profile()
        old = swell.tide.sources(prior)
        new = swell.sources(pins)
        base = swell.flint.base
        self.assertEqual(
            {name for name in old if new[name] != old[name]}, {base.m.PHASE, base.QUAD}
        )
        phase = new[base.m.PHASE].replace(swell.GAPS, "")
        self.assertEqual(phase, old[base.m.PHASE])
        self.assertEqual(
            new[base.QUAD].replace(swell.SAMPLE, swell.tide.SAMPLE), old[base.QUAD]
        )
        self.assertIn("missed < .55 * single", swell.GAPS)
        self.assertNotIn("pick", swell.GAPS)
        self.assertIn("!following", swell.GAPS)
        self.assertIn("t == prior", swell.GAPS)
        self.assertIn("missed < distance(actual, 3.*pace)", swell.GAPS)
        self.assertIn("chain == 0.", swell.SAMPLE)
        self.assertIn("smoothstep(6.,8.,spacing)", swell.SAMPLE)
        self.assertEqual(
            {k for k, v in pins["shaders"].items() if v != prior["shaders"][k]},
            {"phase", "quad"},
        )
        pins["source"][base.QUAD] = "0" * 64
        with self.assertRaises(ValueError):
            swell.sources(pins)
        with tempfile.TemporaryDirectory() as tmp, self.assertRaises(FileExistsError):
            swell.stage(Path(tmp), None)

    def test_schedules(self):
        seen = set()
        for i in range(extra.COUNT):
            event, (info, offset, start, xy) = extra.schedule(i)
            self.assertEqual(offset[:start], list(range(start)))
            steps = np.diff(offset[start - 1 : start + 7]).tolist()
            self.assertEqual(
                steps,
                [2, 2, 1, 3, 2, 1, 2] if event == "rapid" else [2, 3, 1, 2, 1, 3, 1],
            )
            self.assertEqual(xy.shape, (32, 2))
            seen.update(info["ids"])
        self.assertEqual(len(seen), 12 * extra.COUNT)
        for i in (-1, extra.COUNT):
            with self.assertRaises(ValueError):
                extra.schedule(i)
        for i in range(extra.prior.COUNT):
            _, (info, *_rest) = extra.prior.schedule(i)
            self.assertTrue(seen.isdisjoint(info["ids"]))

    def test_paired_speed(self):
        used = {x for i in range(extra.COUNT) for x in extra.schedule(i)[1][0]["ids"]}
        for i in range(0, extra.PAIRED, 2):
            event, (info, offset, start, xy) = extra.paired(i)
            speed, (other, clock, at, path) = extra.paired(i + 1)
            if i % extra.PER_SET == 0:
                self.assertTrue(used.isdisjoint(info["ids"]))
                used.update(info["ids"])
            self.assertEqual((speed, other, at), (event + "-speed", info, start))
            self.assertEqual(clock, list(range(32)))
            self.assertEqual(offset[:start], clock[:start])
            self.assertNotEqual(offset[start], clock[start])
            np.testing.assert_array_equal(xy, path)
        self.assertEqual(len(used), 24 * extra.COUNT)
        for i in (-1, extra.PAIRED):
            with self.assertRaises(ValueError):
                extra.paired(i)

    def test_repeat_on_different_patches(self):
        used = set()
        for i in range(extra.PAIRED):
            event, (info, times, start, path) = extra.paired(i)
            ids = set(info.pop("ids"))
            for schedule in (extra.held, extra.confirm, extra.final, extra.challenge):
                other, (fresh, order, t, track) = schedule(i)
                self.assertEqual((event, times, start), (other, order, t))
                np.testing.assert_array_equal(path, track)
                patches = fresh.pop("ids")
                self.assertTrue(ids.isdisjoint(patches))
                ids.update(patches)
                self.assertEqual(info, fresh)
            if i % extra.PER_SET == 0:
                self.assertTrue(used.isdisjoint(ids))
                used.update(ids)
        self.assertEqual(len(used), 5 * extra.COUNT * 12)
