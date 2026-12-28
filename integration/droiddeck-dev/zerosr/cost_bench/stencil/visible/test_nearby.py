"""Exercise the boundary screen without footage or hardware."""
import json
from pathlib import Path
import sys
import unittest

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import nearby
import seam


def scalar_row(values):
    return np.repeat(np.array(values, dtype=np.int16)[:, None], 3, axis=1)


class Nearby(unittest.TestCase):
    def test_veto_rebuilds_incident_edges(self):
        original = scalar_row([30, 80, 180])
        trial = scalar_row([0, 180, 255])
        target = scalar_row([30, 180, 180])
        data = np.stack((original, trial, target))[:, None]
        rows = {r['method']: r for r in nearby.compare(np.arange(3), data, (1, 3))}
        self.assertEqual(tuple(rows), nearby.NAMES)
        self.assertEqual((rows['hard']['moved'], rows['hard']['edges'], rows['hard']['inner']), (3, 0, 2))
        bounded = rows['bounded']
        self.assertEqual((bounded['moved'], bounded['edges'], bounded['inner']), (1, 2, 0))
        self.assertEqual((bounded['delta'], bounded['edge_fixed'], bounded['temporal_fixed']), (-300, 2, 2))

    def test_fixed_pixels_cannot_change(self):
        rng = np.random.default_rng(420)
        base = rng.integers(0, 256, (24, 3), dtype=np.int16)
        trial = base.copy()
        trial[[0, 4, 11, 22]] = 255 - trial[[0, 4, 11, 22]]
        stable = (base == trial).all(1)
        near = seam.neighbors(np.arange(24), (4, 6))
        for candidate in nearby.variants(base, trial, near).values():
            self.assertTrue(np.array_equal(candidate[stable], base[stable]))
            self.assertTrue(np.all(np.minimum(base, trial) <= candidate))
            self.assertTrue(np.all(candidate <= np.maximum(base, trial)))

    def test_receipts_retain_previous_scores_and_local_failures(self):
        for raw, key in ((True, 'raw'), (False, 'chain')):
            signed = json.loads((HERE / ('nearby-' + key + '.json')).read_text())
            nearby.validate(signed, raw)
            for row in ([signed] if raw else signed.values()):
                results = row['methods']
                self.assertLess(results['bounded']['delta'], 0)
                self.assertGreater(results['bounded']['with_new_severe'], 0)
                self.assertGreater(results['bounded']['lost_tiles'], 0)
                self.assertGreater(results['pin']['frames_worse'], 0)


if __name__ == '__main__':
    unittest.main()
