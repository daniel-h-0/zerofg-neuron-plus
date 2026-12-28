"""Regression checks for exact patch vectors and the eight-lane search specialization."""
import json
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from strike_probe import ARMS, HERE, build, receipt
from strike_report import audit


class Search(unittest.TestCase):
    def test_neighbor_sources(self):
        # Compare addresses even when the block touches a clamped edge.
        width, count = 4, 8
        for extent in (1, 3, 7, 8, 11, 31):
            for bx in range(extent):
                for by in range(extent):
                    def fetch(x, y):
                        return min(extent - 1, max(0, x)), min(extent - 1, max(0, y))

                    original = [fetch(bx + q % width, by + q // width) for q in range(count)]
                    reads = count
                    for q in range(count):
                        x, y = bx + q % width, by + q // width
                        edge = (fetch(x - 1, y), fetch(x + 1, y), fetch(x, y - 1), fetch(x, y + 1))
                        cells = (edge[0] if q % width == 0 else original[max(0, q - 1)],
                                 edge[1] if q % width == width - 1 else original[min(count - 1, q + 1)],
                                 edge[2] if q < width else original[q % width],
                                 edge[3] if q >= width else original[width + q % width])
                        self.assertEqual(edge, cells)
                        reads += 1 + int(q % width in (0, width - 1))
                    self.assertEqual(reads, 20)

    def test_control_and_inputs(self):
        modules = receipt()
        self.assertEqual(tuple(modules), ARMS)
        self.assertEqual(len(set(modules.values())), len(ARMS))
        previous = HERE.parent / 'camera/lens.sha256'
        current = HERE / 'strike.sha256'

        def inputs(path):
            return [s for s in path.read_text().splitlines() if '  fg-' not in s]

        self.assertEqual(inputs(previous), inputs(current))
        path = HERE / 'strike-software.json'
        self.assertEqual(build.digest(path), 'aa7d5c34c7c8292770bfcc8c44b487c1d814c14acda6f48a5169ad6d5a7aaefb')
        rows = json.loads(path.read_text())
        direct = [r for r in rows if r.get('mode') != 'COMPAT']
        self.assertEqual(sum(r['phases'] * r['rounds'] for r in rows), 1711)
        self.assertEqual(sum(r['phases'] * r['rounds'] for r in direct), 1423)
        self.assertEqual(sum(r['audit']['vectors'] for r in rows), 2574292)
        self.assertEqual(sum(r['audit']['vectors'] for r in direct), 2544340)

    def test_vector_recheck(self):
        rows = [dict(slot='0', phase='1', id='1', round='0')]
        line = 'patch 1 0 4 9176 4294967295 0 0 0'
        self.assertEqual(audit([line], rows, 720)['vectors'], 9176)
        for invalid in ([], [line, line], [line[:-1] + '1'], [line.replace('4294967295', '4294967296')],
                        [line.replace('9176', '9100')], [line.replace(' 4 ', ' 3 ')], [line.replace(' 1 ', ' 0 ')]):
            with self.subTest(invalid=invalid), self.assertRaises(ValueError):
                audit(invalid, rows, 720)

    def test_recorded_driver_pair(self):
        path = HERE / 'strike-device.json'
        self.assertEqual(build.digest(path), 'ad491ba17d5cda819db92469d2fad75ff4eedf4bac8c9215812c9295105c72ea')
        rows = json.loads(path.read_text())
        self.assertEqual(len(rows), 4)
        self.assertTrue(all(r['phases'] == 105 and r['rounds'] == 4 for r in rows))
        for name, faster in zip(ARMS[1:], (127, 167, 139), strict=True):
            self.assertEqual(sum(r[name]['all']['faster'] for r in rows), faster)
            for r in rows:
                sample = r[name]['all']
                self.assertGreater(sample['ordinary_first'], 0)
                if r['driver'] == 'system':
                    self.assertGreater(sample['paired'], 0)
                    self.assertGreater(sample['four_round_paired'], 0)
                    if r['height'] == 720:
                        self.assertEqual(sample['faster'], 0)


if __name__ == '__main__':
    unittest.main()
