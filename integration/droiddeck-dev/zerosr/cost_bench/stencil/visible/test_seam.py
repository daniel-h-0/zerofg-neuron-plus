"""Check the boundary and endpoint controls independent of re-rendering a recording."""
import hashlib
import json
from pathlib import Path
import sys
import unittest

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import seam


class Seam(unittest.TestCase):
    def test_signed_controls_and_failed_transfer(self):
        def receipt(name, digest):
            data = Path(__file__).with_name(name).read_bytes()
            self.assertEqual(hashlib.sha256(data).hexdigest(), digest)
            return json.loads(data)

        def crossing(rows, method):
            group = rows['methods'][method]
            return group['edge_added'] - group['edge_fixed']

        raw = receipt('seam-results.json', '7d8ec8faa85354310d0035c26e15cceffbf6830a9b4305b19cfb473c028079c4')
        chain = receipt('seam-chain.json', 'aeb2f7f799c0bbc4cfcac2b48e00034ecde92601fcd631a85efe81fd5ebd4dc4')
        self.assertEqual(raw['output_sha256'], seam.EXPECTED)
        for rows, expected in zip((raw, chain['pre'], chain['post']),
                                  ((904, 95, -32), (94, 0, -22), (201, 122, 17)), strict=True):
            self.assertEqual(set(rows['methods']), set(seam.METHODS))
            self.assertEqual(tuple(crossing(rows, k) for k in ('hard', 'fade', 'rim')), expected)
            self.assertEqual(len({r['edges'] for r in rows['methods'].values()}), 1)
        self.assertEqual(chain['pre']['methods']['hard']['both'], 86)
        self.assertEqual(chain['post']['methods']['hard']['both'], 77)

    def test_sparse_matches_dense(self):
        dims = (8, 17)
        shape = (3, *dims, 4)
        rng = np.random.default_rng(495)
        base = rng.integers(0, 256, shape, dtype=np.uint8)
        updated = base.copy()
        target = rng.integers(0, 256, shape, dtype=np.uint8)
        updated[0, 0, 0, 2] ^= 127
        updated[2, 1:7, 5:12, :2] ^= 255
        updated[2, 4, 7] = base[2, 4, 7]
        self.assertIsNone(seam.sparse(base, base, target))
        index, data = seam.sparse(base, updated, target)
        full = np.stack((base, updated, target)).reshape(3, 3, -1, 4)[..., :3]
        dense = list(seam.compare(np.arange(8 * 17), full, dims))
        slim = list(seam.compare(index, data, dims))
        self.assertEqual(dense, slim)
        self.assertEqual(slim[0]['edges'], 2)
        self.assertEqual(slim[0]['inner'], 0)
        self.assertEqual(slim[-1]['edges'], 30)
        self.assertEqual(slim[-1]['inner'], 67)

    def test_screen_edge_is_not_an_artificial_seam(self):
        active = np.arange(8) < 6
        near = seam.neighbors(np.arange(8), (1, 8))
        weights = seam.weights(active, near)
        self.assertEqual(weights['fade'][:, 0].tolist()[:6], [8, 8, 7, 6, 5, 4])
        self.assertEqual(weights['rim'][:, 0].tolist()[:6], [8, 8, 8, 8, 8, 2])
        self.assertEqual(weights['linear'][:, 0].tolist()[:6], [8, 8, 8, 6, 4, 2])
        self.assertEqual(weights['smooth'][:, 0].tolist()[:6], [8, 8, 8, 8, 8, 7])

    def test_directional_errors_and_time(self):
        # A 64-level error on one pixel. It contributes one changed
        # boundary and two temporal residual jumps when bracketed by truth.
        data = np.zeros((3, 2, 2, 3), dtype=np.uint8)
        data[0, 0, 0, 0] = 64
        rows = list(seam.compare(np.arange(2), data, (1, 2)))
        hard = [r for r in rows if r['method'] == 'hard']
        self.assertEqual(hard[0]['fixed'], 1)
        self.assertEqual(hard[0]['edge_fixed'], 1)
        self.assertEqual(hard[0]['edge_delta'], -64)
        self.assertEqual(sum(r['temporal_fixed'] for r in hard), 2)
        self.assertEqual(sum(r['temporal_delta'] for r in hard), -128)
        # A reconstructed endpoint may itself have the same error.
        # In that case the trial adds a jump at entry and fixes one
        # at exit. Assuming a perfect endpoint would miss the new jump.
        hard = [r for r in seam.compare(np.arange(2), data, (1, 2), left=data[0, 0])
                if r['method'] == 'hard']
        self.assertEqual(hard[0]['temporal_added'], 1)
        self.assertEqual(sum(r['temporal_delta'] for r in hard), 0)
        data[0, 1, 0, 0] = 64
        hard = [r for r in seam.compare(np.arange(2), data, (1, 2)) if r['method'] == 'hard']
        self.assertEqual([r['temporal_delta'] for r in hard], [-64, -64])


if __name__ == '__main__':
    unittest.main()
