"""Validate both captured GPU runs and their controls without images or Vulkan."""

import csv
import hashlib
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import judge
import pack
import rebuild


def read(name):
    with judge.official(name).open(newline='') as f:
        return list(csv.DictReader(f))


class RecordedPlacement(unittest.TestCase):
    def test_inputs_and_shader_identity(self):
        rebuild.verify_inputs()
        self.assertEqual(len(rebuild.stages()), 4)
        self.assertEqual(len(rebuild.DEFINITIONS), 2)
        self.assertNotEqual(rebuild.STUDY, rebuild.build.FAST)
        self.assertEqual(len(judge.references()[0]), 20)
        self.assertEqual(sum(gap - 1 for gap, _ in judge.schedule()), 14)
        with tempfile.TemporaryDirectory() as tmp:
            dest = Path(tmp) / 'test'
            rebuild.prepare_kit(dest)
            self.assertEqual(
                pack.digest(dest / 'kit.cc'),
                'f9b319a19810bd8f83762bb4aefa2ee65c18149c6444306392c1876f53a39e13',
            )
            before = dest / 'packets.h'
            before.write_bytes(b'stale')
            with self.assertRaisesRegex(ValueError, 'source registry'):
                pack.pack(dest, before, dest / 'absent')
            self.assertFalse((dest / 'absent').exists())
            with patch.object(judge, 'ROOT', dest):
                (dest / 'reports.sha256').write_text('stale')
                with self.assertRaisesRegex(ValueError, 'report manifest'):
                    judge.official('software.csv')
                (dest / 'inputs.csv').write_text('stale')
                with self.assertRaisesRegex(ValueError, 'input manifest'):
                    judge.references()

    def test_shader_arrays_cannot_alias(self):
        modules = [hashlib.sha256(bytes([v])).digest() for v in range(8)]
        data = b''.join(modules)
        rebuild.verify_modules(data, modules)
        for payload, expected in (
            (data[:-1], modules),
            (data + modules[0], modules),
            (data, modules[:7]),
            (data, modules[:7] + modules[:1]),
        ):
            with self.assertRaises(ValueError):
                rebuild.verify_modules(payload, expected)

    def test_hardware(self):
        expected = {
            'system': (436696, 17406, -142449, -171813, 0.00255, 4.69833, 11.96833),
            'turnip': (436695, 17401, -142349, -171714, -0.03479, 3.73974, 12.92693),
        }
        for result in judge.verify_evidence():
            scores, timing = result['scores'], result['timing']
            score, cost = scores['all'], timing['all']
            self.assertEqual(result['rows'], 1120)
            self.assertEqual((score['phases'], score['improved'], score['regressed']), (280, 102, 6))
            self.assertEqual((score['fixed'], score['added'], score['single']), (613, 58, -307))
            self.assertEqual((score['worst_gain'], score['worst_loss']), (516, 284))
            self.assertEqual(
                [timing[k]['pairs'] for k in ('all', 'x2', 'x3', 'x4', 'on', 'off')],
                [320, 160, 80, 80, 124, 196],
            )
            for name in judge.references()[0]:
                self.assertLessEqual(scores[name]['rgb'], 0)
                self.assertLessEqual(scores[name]['severe'], 0)
            measured = (
                score['baseline_severe'],
                score['changed'],
                score['rgb'],
                score['temporal'],
                cost['paired_change_ms'],
                cost['trial_p90_ms'],
                cost['fg_headroom_60hz_ms'],
            )
            self.assertEqual(measured, expected.pop(result['driver']))
        self.assertFalse(expected)

    def test_compare_drivers_within_common_inputs(self):
        diffs = {'crc0': 0, 'crc1': 0, 'changed': 0}
        a, b = (read(driver + '-fg-720.csv') for driver in ('system', 'turnip'))
        for x, y in zip(a, b, strict=True):
            if x['round'] != '0':
                continue
            for name in ('crcA', 'crcB', 'crcGT', 'fixed', 'added'):
                self.assertEqual(x[name], y[name])
            for name in diffs:
                diffs[name] += int(x[name] != y[name])
        self.assertEqual(diffs, {'crc0': 279, 'crc1': 279, 'changed': 5})

    def test_invalid_rows(self):
        original = read('system-fg-720.csv')
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / 'test.csv'

            def reject(rows):
                with path.open('w', newline='') as f:
                    writer = csv.DictWriter(f, fieldnames=judge.FIELDS)
                    writer.writeheader()
                    writer.writerows(rows)
                with self.assertRaises(ValueError):
                    judge.verify(path, 'system')

            reject(original[:-1])
            reject([original[1], original[0], *original[2:]])
            for index, field, value in [
                (0, 'driver', '13'),
                (0, 'first', '1'),
                (0, 'start', '1'),
                (0, 'crcGT', '0'),
                (0, 'ms1', 'nan'),
                (0, 'ms0', '0'),
                (5, 'ms0', '200'),
                (0, 'temporal0', '1'),
                (0, 'changed', '0'),
                (0, 'severe1', '0'),
                (0, 'added', '99999999'),
                (0, 'single0', '99999999'),
                (0, 'worst0', '1'),
                (0, 'q0', '1'),
                (0, 'vertical0', '999999999999'),
                (14, 'crc1', '1'),
                (-1, 'discarded', '0'),
            ]:
                with self.subTest(index=index, field=field):
                    self.assertNotEqual(original[index][field], value)
                    rows = original.copy()
                    rows[index] = dict(rows[index], **{field: value})
                    reject(rows)

    def test_software_limits(self):
        entries = read('software.csv')
        data = {(r['source'], r['method'], r['subset'], int(r['height'])): r for r in entries}
        self.assertEqual(len(data), len(entries))
        for row in entries:
            self.assertEqual(len(bytes.fromhex(row['chain'])), 32)
            self.assertLessEqual(int(row['wins']) + int(row['losses']), int(row['changed_phases']))
            self.assertLessEqual(int(row['changed_phases']), int(row['phases']))
            if row['fixed']:
                self.assertEqual(
                    int(row['fixed']) - int(row['added']), int(row['severe0']) - int(row['severe1'])
                )

        def compare(source, subset='all', height=720, method='witness'):
            r = data[source, method, subset, height]
            return (
                int(r['phases']),
                int(r['rgb1']) - int(r['rgb0']),
                int(r['severe1']) - int(r['severe0']),
            )

        self.assertEqual(compare('recordings'), (1786, -686619, -2752))
        self.assertEqual(compare('recordings', 'others'), (1415, -482361, -1916))
        self.assertEqual(compare('ev4', 'panel', method='removed'), (19, 2353717, 3701))
        self.assertEqual(compare('ev4', 'panel', method='cell'), (19, 1833524, 5156))
        self.assertEqual(compare('ev4', 'panel'), (19, 20, 0))
        self.assertEqual(compare('ev4', 'panel', 1080), (19, 0, 0))
        self.assertEqual(compare('edits'), (448, 50841, 159))
        self.assertEqual(compare('edits', 'a1'), (6, 26138, 79))
        self.assertEqual(compare('edits', 'diamonds'), (6, 7879, 53))
        self.assertEqual(compare('edits', 'a5'), (6, 19162, 52))
        self.assertEqual(compare('canopy'), (324, 2347, -92))
        self.assertEqual(compare('canopy', height=1080), (324, -320283, -2485))
        self.assertEqual(compare('canopy', 'gap'), (216, 18755, 51))
        self.assertEqual(compare('canopy', 'gap', 1080), (216, 27322, 138))


if __name__ == '__main__':
    unittest.main()
