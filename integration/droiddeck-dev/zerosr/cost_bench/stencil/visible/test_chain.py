"""Check the transition arithmetic and protect against masking per-pair regressions."""
import json
from pathlib import Path
import sys
import unittest

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
from chain import HERE, build, inputs, transitions


class Chain(unittest.TestCase):
    def test_transition_error_uses_actual_reconstructed_endpoints(self):
        # Midpoint RGB gets closer to truth but the errors vary more.
        source = np.full((1, 1, 4), 180, dtype='u1')
        truth = np.full_like(source, 100)
        initial = np.full_like(source, 170)
        trial = np.full_like(source, 120)
        r = transitions(source, source, truth, truth, truth, initial, trial, np.zeros((1, 1), dtype='u1'))
        self.assertEqual((r['into'], r['back'], r['residual']), (150, 150, 300))
        r = transitions(truth, source, truth, truth, truth, initial, trial, np.zeros((1, 1), dtype='u1'))
        self.assertEqual((r['into'], r['back'], r['residual']), (-150, 150, 0))

    def test_full_byte_range_and_changed_region_counts(self):
        a = np.zeros((1, 5, 4), dtype='u1')
        b = np.full_like(a, 255)
        x, y = b.copy(), a.copy()
        x[0, 1] = y[0, 1]
        labels = np.array([[6, 6, 2, 5, 7]], dtype='u1')
        r = transitions(a, a, b, a, b, x, y, labels)
        self.assertEqual(r['residual'], -4 * 3 * 2 * 255)
        self.assertEqual((r['hud'], r['foreground'], r['exposed']), (1, 2, 1))

    def test_two_different_forest_exceptions(self):
        path = HERE / 'chain-results.json'
        self.assertEqual(build.digest(path), 'f11006f18965d2f909ed4cabc2cd280cc368aff725a7c321fc4b91d84ef048a1')
        results = json.loads(path.read_text())
        for k, result in results.items():
            mode, height = k.split('-')
            pin = inputs()[height][mode]
            self.assertEqual((result['all']['pairs'], result['replay']), (pin['rows'], pin['replay']))
            for key in ('hud', 'foreground', 'exposed'):
                self.assertEqual(result['all'][key], 0)
        exceptions = results['pre-720']['exceptions']
        self.assertEqual([(r['clip'], r['start'], r['delta'], r['residual']) for r in exceptions],
                         [('forest_slats_1_rw1', 14, -18, 8), ('forest_clean_0_rw1', 17, 1, -12)])
        for key in ('pre-1080', 'post-720', 'post-1080'):
            self.assertEqual(results[key]['exceptions'], [])
        for mode, expected in (('pre', (90, 87, 87, 86, 73, 29, 486, 52)),
                               ('post', (82, 77, 77, 77, 69, 18, 392, 24))):
            rows = [results[f'{mode}-{h}']['all'] for h in (720, 1080)]
            fields = ('pairs', 'better', 'smoother', 'both', 'winners_with_loss', 'winners_with_added',
                      'fixed', 'added')
            self.assertEqual(tuple(sum(r[k] for r in rows) for k in fields), expected)


if __name__ == '__main__':
    unittest.main()
