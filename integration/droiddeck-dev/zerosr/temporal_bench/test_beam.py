"""Check Beam's compiler inputs, phase state and paired delivery schedules."""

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
        import recurrent_beam as beam
        import recurrent_signal as signal


@unittest.skipIf(np is None, "requires NumPy")
class Beam(unittest.TestCase):
    def setUp(self):
        self.record = json.loads(beam.RECORD.read_bytes())

    def test_no_new_images_and_two_new_phase_slots(self):
        base = beam.base
        parent = json.loads(beam.arc.RECORD.read_bytes())
        old = beam.arc.sources(parent)
        new = beam.sources(self.record)
        self.assertEqual(
            {k for k in old if old[k] != new[k]},
            {base.PASS, base.r.FRAGMENT, base.m.PHASE, base.QUAD},
        )
        self.assertEqual(
            old[base.PASS].replace("phase[b], 9, 1", "phase[b], 11, 1"),
            new[base.PASS],
        )
        phase = new[base.m.PHASE]
        self.assertIn("at.x == 10 ? forecast : at.x == 9 ? costs", phase)
        self.assertIn("ready && (following || prior != 0 || t != prior)", phase)
        self.assertIn("if (onHold) forecast = memory;", phase)
        self.assertIn("if (pc.cfg.w > .5 && pc.st.y < .5)", beam.STATE)
        self.assertIn("if (releasing && track.y <= 3.", phase)
        for k in (base.m.PHASE, base.r.FRAGMENT):
            for call in ("textureLod(", "placed(", "uniform sampler"):
                self.assertEqual(old[k].count(call), new[k].count(call))

    def test_repeat_and_cooldown_are_distinct(self):
        new = beam.sources(self.record)
        quad, frag = new[beam.base.QUAD], new[beam.base.r.FRAGMENT]
        self.assertIn("if (abs(chain) > .5) travel.w = 0.;", quad)
        self.assertIn("if (chain > .5) travel.z = -1.;", quad)
        self.assertIn("affinity *= float(distance(move, pc.jit.xy) < .05);", frag)
        stop = "if (travel.z < 0.) F = vec2(0.);"
        self.assertEqual(frag.count(stop), 1)
        self.assertLess(frag.index(stop), frag.index("uh = uv + F * kh"))
        self.assertLess(frag.index("F = mix(F, target"), frag.index(stop))

    def test_projection_and_tint(self):
        frag = beam.sources(self.record)[beam.base.r.FRAGMENT]
        self.assertEqual(frag.count("shown.x -= .60 * dot(tintAmount,"), 2)
        branch = frag.index("if (usage * portion > 0. && range > 3. / 255.)")
        correction = frag.index("mediump float correction =")
        self.assertLess(branch, frag.index("vec2 arcFlow"))
        self.assertLess(frag.index("dot(tintAmount,"), correction)
        self.assertGreater(frag.rindex("dot(tintAmount,"), correction)
        self.assertEqual(frag.count("shown.x += arcGate * clamp("), 1)
        self.assertNotIn("mediump vec2 arcFlow", frag)
        self.assertEqual(frag.count("mediump vec4 tap"), 6)

    def test_pins_and_fresh_destination(self):
        self.record["source"][beam.base.m.PHASE] = "0" * 64
        with self.assertRaises(ValueError):
            beam.sources(self.record)
        with tempfile.TemporaryDirectory() as tmp, self.assertRaises(FileExistsError):
            beam.stage(Path(tmp), None)

    def test_four_matched_deliveries(self):
        seen = set()
        for j in range(len(signal.ROWS)):
            rows = [signal.schedule(4 * j + i) for i in range(4)]
            self.assertEqual([e for e, _ in rows], list(signal.EVENTS))
            first, acceleration, burst, stall = [r for _, r in rows]
            info, skipped, start, xy = first
            self.assertEqual(len(set(info["ids"])), 12)
            self.assertTrue(seen.isdisjoint(info["ids"]))
            seen.update(info["ids"])
            np.testing.assert_array_equal(xy, acceleration[3])
            self.assertEqual(acceleration[1], list(range(32)))
            self.assertEqual(skipped[start], start + 1)
            self.assertEqual(burst[1][-1], 36)
            self.assertEqual(stall[1][-1], 31)
            for _, (scene, offset, at, pos) in rows:
                self.assertEqual(scene, info)
                self.assertEqual(start, at)
                self.assertEqual(offset[:start], list(range(at)))
                self.assertLessEqual(np.max(np.abs(pos)), 28)
        for i in (-1, signal.COUNT):
            with self.assertRaises(ValueError):
                signal.schedule(i)


if __name__ == "__main__":
    unittest.main()
