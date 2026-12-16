"""The worker must never receive a hidden picture, including in cadence controls."""
import importlib.util
from pathlib import Path
from types import SimpleNamespace
import unittest
from unittest.mock import patch

import numpy as np

if __package__:
    from . import clip_reference_score as study
else:
    import clip_reference_score as study


class Survey(unittest.TestCase):
    @unittest.skipUnless(importlib.util.find_spec("cv2"), "requires OpenCV")
    def test_scoring_interval(self):
        table = dict(sha256="hash")
        with patch.object(study.reference, "load", return_value=table), \
             patch.object(study, "digest", return_value="hash"), \
             patch.object(study.reference, "survey", return_value=[]) as sample:
            args = ("movie", "receipt", "exe", [69, 70], 720)
            self.assertEqual(list(study.compare(*args)), [])
            sample.assert_called_once_with(table, seconds=20)
            sample.reset_mock()
            self.assertEqual(list(study.compare(*args, seconds=10)), [])
            sample.assert_called_once_with(table, seconds=10)

    def test_fixed_and_extra_schedules(self):
        base = [(1, 2), (1, 4), (2, 2)]
        for i in range(3):
            self.assertEqual(list(study.schedules(i)), base)
        for i in (3, 4):
            self.assertEqual(list(study.schedules(i)), base+[(i, 2)])
        with self.assertRaisesRegex(ValueError, "cadence"):
            list(study.schedules(5))

    @unittest.skipUnless(importlib.util.find_spec("cv2"), "requires OpenCV")
    def test_exact_phase(self):
        a = np.zeros((2, 3, 4), dtype="u1")
        b = np.full_like(a, 254)
        for gap, phase, target in ((4, 1, 64), (4, 2, 127), (4, 3, 191), (2, 1, 127)):
            result = study.control(a, b, np.full_like(a, target), gap, phase)
            self.assertEqual(result["abs_blend"], 0)
            self.assertEqual(result["abs_hold"], 18*target)
            self.assertEqual(result["severe_next"], 0 if target == 191 else 6)

    @unittest.skipUnless(importlib.util.find_spec("cv2"), "requires OpenCV")
    def test_missing_phase(self):
        frames = np.zeros((49, 2, 2, 4), dtype=np.uint8)
        with patch.object(study.clip_quality, "render", return_value=frames[:24, None][:, :0]), \
             self.assertRaisesRegex(ValueError, "incomplete output"):
            list(study.evaluate(Path("test"), [69], frames, dict(start=0, stride=1, count=49)))

    @unittest.skipUnless(importlib.util.find_spec("cv2"), "requires OpenCV")
    def test_schedules_hide_the_right_frames(self):
        ramp = np.arange(49, dtype=np.uint8)
        frames = np.broadcast_to(ramp[:, None, None, None], (49, 2, 2, 4)).copy()
        received = []

        def renderer(command, *, input, **kwargs):
            gap = int(command[2])
            sources = np.frombuffer(input, "u1").reshape(-1, 2, 2, 4)
            received.append(sources[:, 0, 0, 0].tolist())
            result = [((gap-t)*sources[i]+t*sources[i+1])//gap
                      for i in range(len(sources)-1) for t in range(1, gap)]
            return SimpleNamespace(stdout=np.stack(result).tobytes())

        with patch.object(study.clip_quality.subprocess, "run", side_effect=renderer), \
             patch.object(study.mid, "motion", return_value=dict(speed="slow", median=1.)):
            window = dict(start=100, stride=3, count=49)
            rows = list(study.evaluate(Path("test"), [69], frames, window))
        self.assertEqual(received, [list(range(0, 49, step)) for step in (2, 4, 4, 6)])
        self.assertEqual(len(rows), 24+36+12+8)
        self.assertEqual(sum(v["absolute"]+v["abs_blend"] for v in rows), 0)
        for r in rows:
            self.assertEqual(r["target"], r["a"]+r["sample_stride"]*r["phase"])
            self.assertEqual(r["b"], r["a"]+r["sample_stride"]*r["factor"])
            self.assertLessEqual(r["b"], 148)
