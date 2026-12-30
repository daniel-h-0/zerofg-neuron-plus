"""Prism shader assembly and missed projection controls."""

import json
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
        import recurrent_prism as prism
        import recurrent_pulse as pulse


@unittest.skipIf(np is None, "requires NumPy")
class Prism(unittest.TestCase):
    def setUp(self):
        self.record = json.loads(prism.RECORD.read_bytes())

    def test_four_reads_and_unchanged_phase_control(self):
        base = prism.base
        prior = prism.lift
        old = prior.sources(json.loads(prior.RECORD.read_bytes()))
        new = prism.sources(self.record)
        self.assertEqual(new.keys(), old.keys())
        self.assertEqual(
            {k for k in old if new[k] != old[k]}, {base.r.FRAGMENT, base.m.PHASE}
        )
        ctrl = prism.sources(self.record, phase_only=True)
        focal = prior.focal.sources(json.loads(prior.focal.RECORD.read_bytes()))
        self.assertEqual(ctrl, {**focal, base.m.PHASE: new[base.m.PHASE]})
        frag = new[base.r.FRAGMENT]
        self.assertEqual(
            frag.count("textureLod("), old[base.r.FRAGMENT].count("textureLod(") + 4
        )
        self.assertNotIn("@PROJECTION@", frag)
        self.assertIn("clamp(prism *", frag)
        self.assertIn("cost < min(.46 * steady, .38 * speed)", new[base.m.PHASE])

    def test_factors_fail_closed(self):
        params = self.record["weights"]
        for side, value in (
            ("left", np.zeros((16, 5))),
            ("right", np.full((5, 16), np.nan)),
            ("left", np.full((24, 5), np.inf)),
            ("right", []),
        ):
            with self.assertRaises(ValueError):
                prism.project({**params, side: value})
        params["left"][2][0] += 1
        with self.assertRaises(ValueError):
            prism.sources(self.record)
        with tempfile.TemporaryDirectory() as tmp, self.assertRaises(FileExistsError):
            prism.stage(Path(tmp), None)

    def test_only_skips_change_jitter(self):
        self.assertEqual(len(set(pulse.ROWS)), 40)
        for i in range(20):
            a, (scene, offset, start, xy) = pulse.schedule(i)
            b, (other, normal, index, ref) = pulse.schedule(i + 20)
            self.assertEqual((a, b), ("isolated", "acceleration"))
            self.assertEqual(start, index)
            for k in ("step", "size", "foot", "route"):
                self.assertEqual(scene[k], other[k])
            self.assertTrue(set(scene["ids"]).isdisjoint(other["ids"]))
            self.assertEqual(normal, list(range(32)))
            self.assertEqual(offset, [t + int(t >= start) for t in normal])
            np.testing.assert_array_equal(xy, ref)
            np.testing.assert_array_equal(
                xy[start] - xy[start - 1], np.array(scene["step"]) * 2
            )
            self.assertLessEqual(abs(xy).max(), 28)
        for i in (-1, 40):
            with self.assertRaises(ValueError):
                pulse.schedule(i)
