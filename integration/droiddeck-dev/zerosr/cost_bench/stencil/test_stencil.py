"""No device, Vulkan or private frames needed."""
import csv
from pathlib import Path
import tempfile
import unittest

import packet
import score
from build import FAST, LAYER, STUDY, check_sources, layer_recipe


class Stencil(unittest.TestCase):
    def test_build_is_separate(self):
        recipe = layer_recipe()
        self.assertEqual(recipe['before'], FAST)
        self.assertEqual(recipe['after'], LAYER)
        self.assertNotIn(STUDY, (FAST, LAYER))
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / 'stale').write_text('wrong source')
            with self.assertRaises(ValueError):
                check_sources(root, root)

    def test_preserved_shaders_and_input_chains(self):
        details = packet.receipt()
        self.assertEqual(len(details['fixture']), 4)
        for name, case in details['fixture'].items():
            with self.subTest(name=name):
                self.assertEqual([f['tick'] for f in case['frames']], list(range(34, 41)))
                self.assertEqual(case['coverage']['frames'], 24)
                self.assertEqual(case['coverage']['corrections'], 24)
                self.assertEqual(case['coverage']['locks'], 17)

    def test_software_holdouts(self):
        path = packet.EVIDENCE / 'software.csv'
        self.assertEqual(packet.digest(path),
                         '71dc11d663a450eeb9083da3a7510b4c99d4c5447c6e4666b6c8c0601c3ee87c')
        with path.open() as f:
            rows = list(csv.DictReader(f))
        for name, expected in [('auto', (82, 18, 666154)), ('compat', (82, 18, 728657)),
                               ('held', (648, 432, 12437928)), ('before', (54, 0, 0))]:
            data = [r for r in rows if r['group'] == name]
            def total(key):
                return sum(int(r[key]) for r in data)
            with self.subTest(name=name):
                self.assertEqual(tuple(total(k) for k in ('phases', 'active', 'fixed')), expected)
                self.assertEqual(total('fixed'), total('bar0') - total('bar1'))
                self.assertEqual(total('worse') + total('stray') + total('added'), 0)
                self.assertLessEqual(total('temp1'), total('temp0'))

    def test_recorded_drivers(self):
        measurements = score.verify_evidence()
        self.assertEqual(len(measurements), 4)
        expected = {
            ('system', 720): (223083, 51744, .3499, .0713),
            ('turnip', 720): (223083, 51744, .3251, .0803),
            ('system', 1080): (594596, 84768, .5686, .0748),
            ('turnip', 1080): (594587, 84773, .5348, .0816),
        }
        for trial in measurements:
            driver, h = trial['driver'], trial['height']
            with self.subTest(driver=driver, height=h):
                scorecard = trial['scores']
                timing = trial['timing']
                bars = scorecard['matched']
                self.assertEqual((bars['bar0'], bars['bar1'], timing['matched']['paired_median_ms'],
                                  timing['clean']['paired_median_ms']), expected[driver, h])
                self.assertEqual(sum(v['phases'] for v in scorecard.values()), 105)
                self.assertEqual(sum(v['activated'] for v in scorecard.values()), 45)
                self.assertGreater(min(bars['early'], bars['late']), 0)
                self.assertEqual(timing['matched']['pairs'], 18)
                self.assertEqual(timing['clean']['pairs'], 12)
                self.assertEqual(timing['on']['pairs'] + timing['off']['pairs'], 106)

    def test_reject_stale_and_harmful_reports(self):
        rows = score.load(score.official('system-fg-720.csv'))
        def reject(altered):
            with tempfile.TemporaryDirectory() as work:
                path = Path(work) / 'bad.csv'
                with path.open('w', newline='') as f:
                    writer = csv.DictWriter(f, score.FIELDS)
                    writer.writeheader()
                    writer.writerows(altered)
                with self.assertRaises(ValueError):
                    score.verify(path, 720, 'system')
        reject(rows[1:])
        reject([rows[1], rows[0]] + rows[2:])
        reject(rows + [rows[0]])
        for i, key, value in [
                (1, 'driver', '18'), (6, 'crcA', '0'), (7, 'crcB', '0'), (8, 'crcGT', '0'),
                (10, 'phase', '9'), (12, 'first', '1'), (16, 'ms0', '0'), (20, 'ms1', 'nan'),
                (21, 'mismatch', '1'), (22, 'alpha', '1'), (23, 'stray', '1'), (24, 'worse', '1'),
                (25, 'off', '1'), (26, 'added', '1'), (302, 'crc0', '111'), (320, 'discarded', '0'),
                (360, 'severe1', '99')]:
            with self.subTest(index=i, key=key):
                self.assertNotEqual(rows[i][key], value)
                damaged = rows[:]
                damaged[i] = dict(rows[i], **{key: value})
                reject(damaged)


if __name__ == '__main__':
    unittest.main()
