"""Offline tests of the filtered replay, with no device or images."""
import csv
from itertools import groupby
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import build
import score


def rows(name):
    with score.official(name, True).open(newline='') as f:
        return list(csv.DictReader(f))


def sum_fields(records, fields):
    return tuple(sum(int(r[key]) for r in records) for key in fields.split())


class FilteredStencil(unittest.TestCase):
    def test_pins_and_frozen_command_sequence(self):
        build.check_filtered_inputs()
        self.assertEqual(len({build.FAST, build.LAYER, build.STUDY, build.FILTERED}), 4)
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            host = build.prepare_filtered_kit(path / 'host', True)
            arm = build.prepare_filtered_kit(path / 'arm', False)
            for tree in (host, arm):
                self.assertEqual((tree / 'compare.h').read_bytes(),
                                 (build.HERE / 'compare.h').read_bytes())
            self.assertIn('#include "timing.h"', (host / 'kit.cc').read_text())
            self.assertNotIn('timing.h', (arm / 'kit.cc').read_text())
            with patch.object(score, 'FILTERED', path):
                (path / 'reports.sha256').write_text('stale')
                with self.assertRaisesRegex(ValueError, 'list has changed'):
                    score.official('timing.csv', True)

    def test_driver_receipts(self):
        controls = {
            ('system', 720): (53, 268836, .2182, .1260, .3853, 5.9035),
            ('turnip', 720): (53, 268836, .2232, .1302, .3629, 4.7596),
            ('system', 1080): (64, 1047394, .2967, .1374, .6099, 11.4020),
            ('turnip', 1080): (64, 1047398, .3028, .1351, .5851, 9.2967),
        }
        pairs = list(score.filtered_pairs())
        self.assertEqual((len(pairs), sum(f - 1 for _, _, f in pairs)), (83, 177))
        for result in score.verify_evidence(filtered=True):
            key = result['driver'], result['height']
            with self.subTest(key=key):
                scores, times = result['scores'], result['timing']
                groups = [scores[k] for k in ('raw', 'half', 'box', 'contrast')]
                self.assertEqual(sum_fields(groups, 'phases changed'),
                                 (177, sum(scores[k]['changed'] for k in ('matched', 'new', 'crossing'))))
                self.assertEqual(sum_fields(groups, 'added worse stray alpha mismatch off'), (0,) * 6)
                self.assertEqual(sum_fields([scores['clean'], scores['reject']], 'phases activated'), (111, 0))
                self.assertEqual(times['on']['pairs'] + times['off']['pairs'], 166)
                outcome = (*sum_fields(groups, 'activated fixed'),
                           *(times[k]['paired_median_ms'] for k in ('all', 'clean', 'on')),
                           times['all']['trial_p90_ms'])
                self.assertEqual(outcome, controls.pop(key))
        self.assertFalse(controls)

    def test_raw_arms_match_original(self):
        for driver in ('system', 'turnip'):
            for height in (720, 1080):
                name = f'{driver}-fg-{height}.csv'
                first = {(r['round'], r['case'], r['start']): r
                         for r in score.load(score.official(name)) if int(r['start'])}
                raw = [r for r in rows(name) if r['case'].startswith('raw.')]
                self.assertEqual(len(raw), 36)
                for r in raw:
                    key = r['round'], r['case'].split('.')[1], r['start']
                    for field in ('crcA', 'crcB', 'crcGT', 'crc0', 'crc1'):
                        self.assertEqual(r[field], first[key][field])

    def test_reject_corruption(self):
        original = rows('turnip-fg-720.csv')
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'modified.csv'

            def reject(data):
                with path.open('w', newline='') as f:
                    writer = csv.DictWriter(f, score.FIELDS)
                    writer.writeheader()
                    writer.writerows(data)
                with self.assertRaises(ValueError):
                    score.verify(path, 720, 'turnip', True)

            reject(original[:-1])
            reject(original[:50] + original[50:52][::-1] + original[52:])
            for field, value in [('added', '1'), ('off', '1'), ('driver', '8'), ('ms0', 'nan'),
                                 ('crcGT', '0'), ('discarded', '0'), ('case', 'raw.town_clean')]:
                with self.subTest(field=field):
                    self.assertNotEqual(original[-1][field], value)
                    reject(original[:-1] + [dict(original[-1], **{field: value})])

    def test_hidden_change_time(self):
        data = rows('timing.csv')
        self.assertEqual(len(data), 36)
        seen = set()
        for key, group in groupby(data, lambda r: (r['filter'], r['phase'])):
            triple = list(group)
            self.assertEqual([r['event'] for r in triple], ['steady', 'early', 'late'])
            for field in ('crcA', 'crcB', 'crc0', 'crc1', 'changed'):
                self.assertEqual(len({r[field] for r in triple}), 1)
            self.assertEqual(len({r['crcGT'] for r in triple}), 3)
            seen.add(key)
        self.assertEqual(len(seen), 12)
        for event, expected in [('steady', (24375, 0, 0, 0)), ('early', (2325, 10083, 57232, 36010)),
                                ('late', (5751, 8035, 50898, 24347))]:
            samples = [r for r in data if r['event'] == event]
            self.assertEqual(sum_fields(samples, 'fixed added worse stray'), expected)
            before, after = sum_fields(samples, 'rgb0 rgb1')
            self.assertEqual(after < before, event == 'steady')

    def test_software_summary(self):
        data = rows('software.csv')
        cases = {
            ('first', 'geometry'): (528, 15, 104156), ('vertical', 'geometry'): (528, 39, 141506),
            ('vertical', 'sign'): (486, 64, 346965), ('approx', 'sign'): (486, 38, 105367),
            ('vertical', 'before'): (54, 0, 0), ('approx', 'before'): (54, 3, 3695),
        }
        for (trial, group), expected in cases.items():
            selected = [r for r in data if (r['trial'], r['group']) == (trial, group)]
            self.assertEqual(sum_fields(selected, 'phases active fixed'), expected)
            self.assertEqual(sum_fields(selected, 'added worse stray'), (0, 0, 0))
            if trial == 'vertical':
                decoded = [r for r in selected if r['method'] in ('avc18', 'avc32', 'jpeg', 'bilinear', 'rgb')]
                self.assertFalse(any(int(r['changed']) for r in decoded))
        for r in data:
            self.assertRegex(r['chain'], '^[0-9a-f]{64}$')
        registered = [r for r in data if r['group'] == 'registered']
        self.assertEqual([sum_fields([r], 'phases active') for r in registered], [(1786, 0)] * 2)
        self.assertEqual(registered[0]['chain'], registered[1]['chain'])


if __name__ == '__main__':
    unittest.main()
