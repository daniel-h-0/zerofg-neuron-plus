from pathlib import Path
import sys
import tempfile
import unittest

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import control_score as study


def reference(last, *frames):
    x, t, old, a, new, b = [f[..., :3].astype(np.int16) for f in frames]

    def total(arrays):
        return sum(np.abs(q).sum() for q in arrays)

    def severe(arrays):
        return sum((np.max(np.abs(q), axis=2) >= 64).sum() for q in arrays)

    def edges(z):
        return [np.diff(z, axis=i) for i in (0, 1)]

    e = x - t
    changes = [e - (old - a)] + ([e - (new - b)] if last else [])
    return dict(rgb=total([e]), severe=severe([e]), gradient=total(edges(e)), bad_gradient=severe(edges(e)),
                temporal=total(changes), bad_temporal=severe(changes),
                amplitude=total(edges(x)), reference=total(edges(t)))


class ControlChecks(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.folder = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.folder.cleanup)
        cls.measure = staticmethod(study.scorer(Path(cls.folder.name)))

    def test_temporal_controls(self):
        a = np.array([[[250, 0, 127, 0]]], dtype=np.uint8)
        b = np.array([[[255, 255, 128, 255]]], dtype=np.uint8)
        for phase, factor, expected in ((1, 2, [253, 128, 128, 128]),
                                        (2, 3, [253, 170, 128, 170]),
                                        (3, 4, [254, 191, 128, 191])):
            c = study.controls(a, b, phase, factor)
            self.assertIs(c['hold'], a)
            self.assertIs(c['nearest'], a if factor == 2 else b)
            self.assertEqual(c['blend'].tolist(), [[expected]])

    def test_any_channel_once_no_alpha(self):
        a = np.array([[[0, 130, 250, 255], [0, 255, 255, 0]]], dtype=np.uint8)
        b = np.array([[[63, 67, 187, 0], [0, 191, 190, 0]]], dtype=np.uint8)
        result = self.measure(True, a, b, a, b, a, b)
        self.assertEqual([result[k] for k in ('rgb', 'severe', 'temporal')], [318, 1, 0])

    def test_independent_spatial_and_temporal_counts(self):
        rng = np.random.default_rng(4629)
        for shape in ((1, 1), (5, 1), (1, 6), (6, 8), (9, 19)):
            for gap in (2, 3, 4):
                frames = rng.integers(256, size=(3 * gap + 1, *shape, 4), dtype=np.uint8)
                a, b, left, right = frames[:4]
                truth, x, y = np.split(frames[4:], 3)
                args = a, b, truth, x, y
                expected = study.scores(reference, *args, left=left, right=right)
                measured = study.scores(self.measure, *args, left=left, right=right)
                self.assertEqual(measured, expected)
                # Check both outgoing and incoming transitions independently of phase dispatch.
                sequence = [(left, a), *zip(truth, x, strict=True), (right, b)]
                errors = np.stack([p[..., :3].astype(np.int16) - t[..., :3] for t, p in sequence])
                value = np.abs(np.diff(errors, axis=0)).sum()
                self.assertEqual(sum(m['control']['temporal'] for m in measured), value)

    def test_count_ties_and_phase_denominator(self):
        def frame(x):
            return dict(rgb=x, temporal=100 - x, gradient=0)
        scores = [dict(hold=frame(x), control=frame(5)) for x in (2, 5, 8)]
        out = study.pool([dict(height=720, scores=scores)])
        self.assertEqual(out['hold']['rgb_control_better'], 1)
        self.assertEqual(out['hold']['rgb_control_worse'], 1)
        self.assertEqual(out['hold']['gradient_control_better'], 0)
        self.assertEqual(out['pixels'], 3 * 720 * 1280)
        self.assertEqual(out['frames'], 3)


if __name__ == '__main__':
    unittest.main()
