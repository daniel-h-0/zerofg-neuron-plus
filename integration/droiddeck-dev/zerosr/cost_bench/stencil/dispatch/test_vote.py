"""Check the integer-center weights, retained controls and balanced holdout scoring."""
import json
import math
from pathlib import Path
import struct
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from cache_report import digest  # noqa: E402
from halo_report import order, score  # noqa: E402
import scores  # noqa: E402
import vote_probe as probe  # noqa: E402
from vote_report import rw1  # noqa: E402


def float32(value):
    return struct.unpack('f', struct.pack('f', value))[0]


def fixture(kind):
    clips = kind == 'real'
    h = 720 if clips else 1080
    mode = 'shaders' if clips else 'descriptor'
    controls = scores.reference(mode, 'system', h) if clips else rw1('system')
    for r, i, phase in scores.ordered_schedule(mode, h, controls, 4):
        pair, start, n, _, a, b, ref = controls[i, phase]
        for slot in range(2):
            name = order(i, r, slot, probe.PAIR)
            values = (8, h, i, r, pair, start, n, phase, int(r == 3), slot, name, a, b, ref, ref,
                      0, 0, 0, 4 - int(name == 'whole') + slot / 4)
            yield dict(zip(scores.FIELDS['shaders'], map(str, values), strict=True))


class WholePixel(unittest.TestCase):
    def test_pixel_center_reuses_the_same_filtered_coordinate(self):
        for size in (66, 67, 80, 97, 720, 1080, 1280, 1920, 4096):
            for x in range(-64, size + 65):
                p = float32(x + .5)
                t = float32(math.floor(p - .5) + .5)
                f = float32(p - t)
                w0 = f * (-.5 + f*(1 - .5*f))
                w1 = 1 + f*f*(-2.5 + 1.5*f)
                w2 = f * (.5 + f*(2 - 1.5*f))
                w3 = f*f*(-.5 + .5*f)
                self.assertEqual((w0, w1, w2, w3), (0, 1, 0, 0))
                self.assertEqual(float32((t + w2 / (w1 + w2)) / size), float32(p / size))
        patch = (probe.HERE / 'vote-whole.patch').read_text()
        self.assertIn('+  if (f != vec2(0.0)) {', patch)
        self.assertNotIn('-  // Gather the same', patch)

    def test_modules_and_prior_inputs(self):
        modules = probe.verify()
        self.assertEqual(tuple(modules), probe.ARMS)
        self.assertEqual(len({v for shaders in modules.values() for v in shaders.values()}), 16)
        self.assertEqual(digest(probe.HERE / 'vote.sha256'), probe.MANIFEST)
        self.assertEqual(digest(probe.HERE / 'whole.sha256'), probe.HOLDOUT)
        for driver in ('system', 'turnip'):
            controls = rw1(driver)
            self.assertEqual(len(controls), 69)
            self.assertEqual(len({i for i, _ in controls}), 45)
            self.assertEqual(sum(row[3] == 'unknown_sequence' for row in controls.values()), 6)
            self.assertEqual(sum(row[3] == 'discontinuous' for row in controls.values()), 6)

    def test_merged_pair_order_and_checksums(self):
        for kind, h, total in [('real', 720, 320), ('rw1', 1080, 90)]:
            def check(rows):
                return score(rows, 'system', h, kind, arms=probe.PAIR,
                             rw1=rw1('system') if kind == 'rw1' else None)
            rows = list(fixture(kind))
            result = check(rows)['whole']
            self.assertEqual(result['all']['pairs'], total)
            self.assertEqual(result['all']['paired'], -1)
            self.assertEqual(result['all']['ordinary_first'], -.75)
            self.assertEqual(result['all']['trial_first'], -1.25)
            self.assertEqual(result['all']['four_round_faster'], total // 2)
            groups = [v for k, v in result.items() if k not in ('all', '2', '3', '4')]
            self.assertEqual(sum(v['pairs'] for v in groups), total)
            for field in ('id', 'factor', 'round', 'pair', 'phase', 'abandon', 'driver', 'slot', 'arm',
                          'crcA', 'crcB', 'result', 'ref', 'changed', 'maximum', 'high', 'ms'):
                bad = list(rows)
                bad[-1] = {**bad[-1], field: 'nan' if field == 'ms' else '99'}
                with self.subTest(kind=kind, field=field), self.assertRaises(ValueError):
                    check(bad)
            with self.assertRaises(ValueError):
                check(rows[:-1])

    def test_paired_software_receipt(self):
        path = probe.HERE / 'whole-software.json'
        self.assertEqual(digest(path), 'f22e04046757091ff8674b11fa74dfe834585a89d5778cc305386f3c66c31db8')
        rows = json.loads(path.read_text())
        self.assertEqual(sum(r['phases'] * r['rounds'] for r in rows), 1501)
        self.assertEqual([r['pairs'] for r in rows if r['kind'] in ('real', 'rw1')], [160, 45])
        self.assertEqual({(r['height'], r['mode']) for r in rows if r['kind'] == 'edge'},
                         {(h, mode) for h in (80, 67) for mode in ('DIRECT', 'COMPAT', 'PACKED', 'TRANSFER')})

    def test_recorded_holdout(self):
        path = probe.HERE / 'whole-results.json'
        self.assertEqual(digest(path), '767c50d694f7b8078254a629b3a6eb51b69b65df66b37e9036e7fb10755aa10e')
        rows = json.loads(path.read_text())
        self.assertEqual([(r['driver'], r['height']) for r in rows],
                         [(d, h) for d in ('system', 'turnip') for h in (720, 1080)])
        self.assertEqual(sum(r['rounds'] * r['phases'] for r in rows), 2792)
        self.assertEqual(sum(r['whole']['all']['pairs'] for r in rows), 820)
        self.assertEqual(sum(r['whole']['all']['faster'] for r in rows), 803)
        for row in rows:
            cells = row['whole']
            self.assertEqual(len(cells), 24 if row['height'] == 720 else 9)
            for cell in cells.values():
                self.assertLess(cell['ordinary_first'], 0)
                self.assertLess(cell['trial_first'], 0)
                self.assertEqual(cell['four_round_faster'] * 2, cell['pairs'])

    def test_recorded_sweep(self):
        software = probe.HERE / 'vote-software.json'
        self.assertEqual(digest(software), '4cca1fe5902e581622bb8ccbab276a877ccfdb00afcd77662917ed87a9a006b4')
        self.assertEqual(sum(r['phases'] for r in json.loads(software.read_text())), 490)
        hardware = probe.HERE / 'vote-results.json'
        self.assertEqual(digest(hardware), 'e5cc1637b1f30effa9e18650b62367195d68746a61d4c6dbb8958034b07c6046')
        rows = json.loads(hardware.read_text())
        self.assertEqual(sum(r['rounds'] * r['phases'] for r in rows), 1680)
        self.assertEqual(sum(r['whole']['all']['faster'] for r in rows), 421)
        self.assertTrue(all(r['whole']['all'][k] < 0 for r in rows for k in ('ordinary_first', 'trial_first')))
        self.assertTrue(all(r['motion']['all']['paired'] > 0 for r in rows))


if __name__ == '__main__':
    unittest.main()
