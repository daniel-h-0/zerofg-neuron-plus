"""Validate the held-out HUD replay and prove scratch-bit and tile-coordinate bounds."""
import json
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import badge_probe as probe
from badge_report import ARMS, HERE, halo_report, rw1
import scores


def fixtures():
    refs = rw1('system')
    for r, i, phase in scores.ordered_schedule('descriptor', 1080, refs, 4):
        pair, start, n, _, a, b, ref = refs[i, phase]
        for slot in range(4):
            name = halo_report.order(i, r, slot, ARMS)
            elapsed = 10 + ((-2, 1, 3, -6)[r] if name == 'stamp' else 0)
            values = (8, 1080, i, r, pair, start, n, phase, int(r == 3), slot, name, a, b, ref, ref,
                      0, 0, 0, elapsed)
            yield dict(zip(scores.FIELDS['shaders'], map(str, values), strict=True))


class Badge(unittest.TestCase):
    def test_stamp_does_not_enter_color_or_doubt(self):
        for code in (0, 1, 17, 31, 63, 127, 128, 255, 511, 512, 987, 1023):
            for doubt in range(2):
                for clear in range(2):
                    word = code | ((1023 - code) << 10) | ((code ^ 723) << 20) | (doubt << 30) | (clear << 31)
                    self.assertEqual((word & 1023, (word >> 10) & 1023, (word >> 20) & 1023),
                                     (code, 1023 - code, code ^ 723))
                    self.assertEqual(((word >> 30) & 1, word >> 31), (doubt, clear))

    def test_bilinear_neighbors_in_shared_patch(self):
        # Exhaust all possible partial tiles at both ends, plus the
        # resolutions in the packet and the final representable width.
        for tile, side in ((8, 4), (16, 6)):
            for width in (*range(64, 98), 720, 1080, 1280, 1920, 16380):
                cells = (width + 3) // 4
                for x in range(width):
                    p = max((x + .5) / 4 - .5, 0)
                    left = min(int(p), cells - 1)
                    origin = x // tile * (tile // 4) - 1
                    for t in (left, min(left + 1, cells - 1)):
                        i = t - origin
                        self.assertIn(i, range(side))
                        self.assertEqual(max(0, min(origin + i, cells - 1)), t)

    def test_shader_and_input_controls(self):
        modules = probe.receipt()
        self.assertEqual(tuple(modules), ARMS)
        self.assertEqual(len({code for row in modules.values() for code in row.values()}), 18)
        original = json.loads((HERE.parent / 'vote-modules.json').read_text())['whole']
        for key in original:
            self.assertEqual(modules['whole'][key], original[key])
            self.assertEqual(modules['cache'][key], original[key])
        for key in ('df_clean_t', 'df_clean_t_rgba8'):
            self.assertEqual(modules['cache'][key], modules['twin'][key])
            self.assertNotEqual(modules['whole'][key], modules['stamp'][key])
        manifest = HERE / 'badge.sha256'
        self.assertEqual(probe.build.digest(manifest), probe.PACKET)
        prior = (HERE.parent / 'whole.sha256').read_text().splitlines()
        self.assertEqual([s for s in manifest.read_text().splitlines() if '  fg-' not in s],
                         [s for s in prior if '  fg-' not in s])

    def test_host_receipt(self):
        path = HERE / 'badge-software.json'
        self.assertEqual(probe.build.digest(path), 'c97eb76e8adadff4efc75404680f21df5ffaf985bc0feda1a635da18fb026ddd')
        data = json.loads(path.read_text())
        self.assertEqual(sum(r['rounds'] * r['phases'] for r in data), 1501)
        self.assertEqual([(r['height'], r['phases']) for r in data if r['kind'] != 'edge'],
                         [(720, 280), (1080, 69)])
        for height in (80, 67):
            self.assertEqual([r['mode'] for r in data if r['height'] == height],
                             ['DIRECT', 'COMPAT', 'PACKED', 'TRANSFER'])

    def test_whole_cost_on_both_drivers(self):
        path = HERE / 'badge-results.json'
        self.assertEqual(probe.build.digest(path), '1eb711134ae6f41e4e2d85deed4b59863e2e7d1dd871af429da7a5d2ee853407')
        data = json.loads(path.read_text())
        self.assertEqual(sum(r['rounds'] * r['phases'] for r in data), 2792)
        self.assertEqual([(r['driver'], r['height']) for r in data],
                         [(d, h) for d in ('system', 'turnip') for h in (720, 1080)])
        for name, warm, averaged in zip(ARMS[1:], (226, 195, 0), (58, 63, 0), strict=True):
            costs = [r[name]['all'] for r in data]
            self.assertEqual(sum(s['pairs'] for s in costs), 820)
            self.assertEqual(sum(s['faster'] for s in costs), warm)
            self.assertEqual(sum(s['four_round_faster'] for s in costs), averaged)
            for key in ('first', 'paired', 'retry', 'four_round_paired'):
                self.assertTrue(all(s[key] > 0 for s in costs))
            self.assertTrue(all(r[name][str(k)]['paired'] > 0 for k in (2, 3, 4) for r in data))
        self.assertLess(data[2]['cache']['all']['trial_first'], 0)
        self.assertGreater(data[2]['cache']['all']['ordinary_first'], 0)

    def test_costs_and_data_rejection(self):
        def check(rows):
            return halo_report.score(rows, 'system', 1080, 'rw1', arms=ARMS, rw1=rw1('system'), periods=True)

        rows = list(fixtures())
        result = check(rows)
        costs = result['stamp']['all']
        self.assertEqual((costs['pairs'], costs['first'], costs['paired'], costs['retry']), (90, -2, 2, -6))
        self.assertEqual((costs['four_round_paired'], costs['four_round_faster']), (-1, 45))
        for key in ('ref', 'changed', 'arm', 'abandon', 'maximum', 'slot', 'phase', 'ms'):
            broken = [{**rows[0], key: '0' if key == 'ms' else '123'}, *rows[1:]]
            with self.subTest(key=key), self.assertRaises(ValueError):
                check(broken)


if __name__ == '__main__':
    unittest.main()
