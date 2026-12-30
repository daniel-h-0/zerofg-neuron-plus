"""Lift reconstruction and the separate split and stall schedules."""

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
        import recurrent_lift as lift
        import recurrent_reentry as reentry


@unittest.skipIf(np is None, "requires NumPy")
class Lift(unittest.TestCase):
    def setUp(self):
        self.record = json.loads(lift.RECORD.read_bytes())

    def test_reuse_existing_reads_and_phase_table(self):
        base = lift.base
        old = lift.focal.sources(json.loads(lift.focal.RECORD.read_bytes()))
        new = lift.sources(self.record)
        self.assertEqual(new.keys(), old.keys())
        self.assertEqual(
            {k for k in old if new[k] != old[k]}, {base.r.FRAGMENT, base.m.PHASE}
        )
        for name in (base.r.FRAGMENT, base.m.PHASE):
            for op in ("texture(", "textureLod(", "texelFetch(", "textureGather("):
                self.assertEqual(old[name].count(op), new[name].count(op))
        control = lift.sources(self.record, phase_only=True)
        self.assertEqual(control, {**old, base.m.PHASE: new[base.m.PHASE]})
        shader = new[base.r.FRAGMENT]
        self.assertEqual(shader.count("float applied ="), 1)
        self.assertIn("if (usage * portion > 0. && range > 3. / 255.)", shader)
        self.assertIn("clamp(lift * strength, -7./255., 7./255.)", shader)
        self.assertNotIn("@PROJECTION@", shader)
        self.assertIn("lead == 2 && lastFlow.w", new[base.m.PHASE])
        self.assertIn("ago[1] < .13 * all", new[base.m.PHASE])

    def test_factors_fail_closed(self):
        params = self.record["weights"]
        for side, value in (
            ("left", np.zeros((16, 5))),
            ("right", np.full((5, 16), np.nan)),
            ("left", np.full((20, 5), np.inf)),
            ("right", []),
        ):
            with self.assertRaises(ValueError):
                lift.project({**params, side: value})
        params["left"][2][0] += 1
        with self.assertRaises(ValueError):
            lift.sources(self.record)
        with tempfile.TemporaryDirectory() as tmp, self.assertRaises(FileExistsError):
            lift.stage(Path(tmp), None)

    def test_offsets_and_camera_advance_together(self):
        self.assertEqual(len(set(reentry.ROWS)), 32)
        self.assertEqual(
            reentry.COUNT, len(reentry.PATTERNS) * len(reentry.rapid.STEPS)
        )
        for i in range(reentry.COUNT):
            event, (info, offset, start, positions) = reentry.schedule(i)
            expected = reentry.PATTERNS[event]
            steps = np.diff(offset)
            np.testing.assert_array_equal(steps[: start - 1], 1)
            np.testing.assert_array_equal(
                steps[start - 1 : start - 1 + len(expected)], np.add(expected, 1)
            )
            np.testing.assert_array_equal(
                np.diff(positions, axis=0)[start - 1 :],
                steps[start - 1 :, None] * info["step"],
            )
            self.assertLessEqual(abs(positions).max(), 28)
            self.assertEqual(info["route"], "worker")
        for i in (-1, reentry.COUNT):
            with self.assertRaises(ValueError):
                reentry.schedule(i)
