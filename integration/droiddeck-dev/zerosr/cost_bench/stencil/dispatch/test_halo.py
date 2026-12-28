"""Bound the halo work, including tiles with partial width or height."""
from collections import Counter
import json
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from cache_report import digest  # noqa: E402
import halo_probe  # noqa: E402
from halo_report import ARMS, order, score  # noqa: E402
import scores  # noqa: E402


def fixture(driver, h):
    controls = scores.reference('descriptor', driver, h)
    for r in range(4):
        for (i, phase), (pair, start, n, _, a, b, original) in controls.items():
            for slot in range(4):
                arm = order(i, r, slot)
                values = (scores.DRIVER[driver], h, i, r, pair, start, n, phase, int(r == 3), slot,
                          arm, a, b, original, original, 0, 0, 0, 4 - int(arm == 'quad'))
                yield dict(zip(scores.FIELDS['shaders'], map(str, values), strict=True))


class Halo(unittest.TestCase):
    def test_geometry(self):
        # In one dimension 4-wide block starts translate every 16 pixels,
        # preserving both the packing lane and the 8-wide parent. Include
        # all residues and the real odd or partial edge cases.
        verified = 0
        for size in (*range(1, 97), 1365, 767, 1279, 1280, 720, 1920, 1080, 4096):
            for b in range((size + 3) // 4):
                if b == 0 or b*4 + 7 >= size:
                    continue
                q = (b-1) // 2
                lo = ((b & 1)+1)*4
                span = Counter(p // 8 for p in range(4*b-4, 4*b+8))
                self.assertEqual(span, {q: lo, q+1: 12-lo})
                self.assertTrue(all(0 <= k // 2 < (size+15) // 16 for k in span))
                for center in range(4*b, 4*b+4):
                    footprint = range(center-4, center+5)
                    self.assertTrue(0 <= min(footprint) and max(footprint) < size)
                    self.assertLessEqual(Counter(p // 8 for p in footprint), span)
                    verified += 1
        self.assertEqual(verified, 16220)
        # The rectangular counts multiply by dimension. A subset of the
        # actual 9x9 samples cannot contribute more than its own area or
        # more than the number flagged in the entire 8x8 parent.
        for left in (4, 8):
            for top in (4, 8):
                for x in range(left, left+4):
                    for y in range(top, top+4):
                        support = Counter((i // 8, j // 8) for i in range(x-4, x+5) for j in range(y-4, y+5))
                        self.assertEqual(sum(support.values()), 81)
                        for (col, row), overlap in support.items():
                            limit = (left if col else 12-left) * (top if row else 12-top)
                            # Place votes in the subwindow first, then exhaust the
                            # rest of that quadrant. No other placement can put
                            # more marks into this window for that vote count.
                            for votes in range(65):
                                self.assertLessEqual(min(votes, overlap), min(votes, limit))
        self.assertTrue(24/81 < .30 < 25/81)
        # Clamping a single marked corner already reaches 25 samples.
        hits = sum(max(0, x) == max(0, y) == 0 for x in range(-4, 5) for y in range(-4, 5))
        self.assertEqual(hits, 25)

    def test_packed_quadrants(self):
        for lane in range(4):
            for n in range(65):
                counts = [64, 1, 24, 25]
                counts[lane] = n
                word = sum(count << (8 * k) for k, count in enumerate(counts))
                self.assertLess(word, 2**32)
                for y in range(2):
                    for x in range(2):
                        offset = 8 * ((x & 1) + 2 * (y & 1))
                        self.assertEqual((word >> offset) & 255, counts[y*2+x])

    def test_packet_and_host_receipt(self):
        halo_probe.verify()
        self.assertEqual(tuple(halo_probe.MODULES), ARMS)
        report = Path(__file__).with_name('halo-software.json')
        self.assertEqual(digest(report), '775b606b0cb2c840b08ce3b44d49e0ae70b072e6dfd00ff05d422da80c1acab6')
        data = json.loads(report.read_text())
        self.assertEqual(sum(item['rounds'] * item['phases'] for item in data), 1642)
        self.assertEqual({(item['width'], item['height'], item['mode']) for item in data if item['kind'] == 'edge'},
                         {(w, h, mode) for w, h in ((66, 80), (97, 67))
                          for mode in ('DIRECT', 'COMPAT', 'PACKED', 'TRANSFER')})

    def test_hardware_receipt(self):
        report = Path(__file__).with_name('halo-results.json')
        self.assertEqual(digest(report), '92fbe01a375f9f84abb4e0faefd22cf3a7f102ed88e4a197096fe1e9d09df6d1')
        data = json.loads(report.read_text())
        self.assertEqual(sum(c['rounds'] * c['phases'] for c in data), 1680)
        cells = [c[arm]['all'] for c in data for arm in ARMS[1:]]
        self.assertEqual([c['pairs'] for c in cells], [106]*12)
        self.assertEqual(sum(c['ordinary_first'] * c['trial_first'] < 0 for c in cells), 11)

    def test_hardware_checks(self):
        rows = list(fixture('system', 720))
        result = score(rows, 'system', 720)
        self.assertEqual(result['quad']['all']['pairs'], 106)
        self.assertEqual(result['quad']['all']['paired'], -1)
        self.assertEqual(result['quad']['all']['four_round_faster'], 53)
        self.assertEqual(result['skip']['all']['paired'], 0)
        for field in ('id', 'factor', 'round', 'pair', 'phase', 'abandon', 'driver', 'slot', 'arm',
                      'crcA', 'result', 'ref', 'changed', 'maximum', 'ms'):
            trial = list(rows)
            trial[-1] = {**trial[-1], field: 'nan' if field == 'ms' else '99'}
            with self.subTest(field=field), self.assertRaises(ValueError):
                score(trial, 'system', 720)
        with self.assertRaises(ValueError):
            score(rows[:-1], 'system', 720)


if __name__ == '__main__':
    unittest.main()
