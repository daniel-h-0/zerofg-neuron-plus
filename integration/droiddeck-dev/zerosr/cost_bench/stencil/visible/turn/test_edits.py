"""Audit edit claims, chronology and failures before accepting any camera backport."""
import json
from pathlib import Path
import sys
import tempfile
import unittest

import numpy as np

HERE = Path(__file__).resolve().parent / 'continuation'
sys.path.insert(0, str(HERE))
import edit_onset
import edit_review
import edit_shader
from edit_rules import choices
from telemetry import read_log


def receipt(name):
    return json.loads((HERE / (name + '.json')).read_bytes())


class Detection(unittest.TestCase):
    def test_thresholds_do_not_override_a_real_cut_or_a_flash(self):
        data = dict(prior=.93, fresh=0, corr=.45, mad=20, mean_delta=2, points=100, dark=0,
                    matches=.20, cost=30, contrast=32, shift=1., cut=0)
        self.assertTrue(choices(data)['warm'])
        self.assertFalse(choices(data)['cautious'])
        for change in (dict(prior=None, fresh=1), dict(prior=.50), dict(mad=15),
                       dict(mean_delta=12), dict(matches=.34), dict(cut=1)):
            self.assertFalse(choices({**data, **change})['warm'])
        self.assertTrue(choices({**data, 'shift': 8})['cautious'])
        self.assertTrue(choices({**data, 'matches': .10})['cautious'])
        self.assertFalse(choices({**data, 'matches': .11})['cautious'])
        self.assertFalse(choices({**data, 'matches': .25, 'dark': .25})['warm'])
        with self.assertRaisesRegex(ValueError, 'missing correlation history'):
            choices({**data, 'fresh': 1})

    def test_validation_errors_and_partial_reductions_fail(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'trace'
            for line in ('VUID-test', 'SYNC-HAZARD', 'Validation Error', 'decision=1,2,3'):
                path.write_text(line + '\n')
                with self.assertRaises(ValueError):
                    read_log(path)

    def test_lighting_preserves_input_and_opacity(self):
        a = np.array([[[5, 128, 240, 255], [0, 7, 255, 255]]], dtype='u1')
        before = a.copy()
        bright = edit_onset.light(a, 1, 3, 'bright')
        np.testing.assert_array_equal(bright[0, 0], [9, 132, 244, 255])
        np.testing.assert_array_equal(bright[0, 1], [4, 11, 255, 255])
        contrast = edit_onset.light(a, 3, 3, 'contrast')
        np.testing.assert_array_equal(contrast[0, 0], [0, 128, 255, 255])
        np.testing.assert_array_equal(a, before)
        for source in edit_onset.SELECT:
            self.assertTrue(set(edit_onset.LIT[source]) <= set(edit_onset.SELECT[source]))

    def test_native_and_synthesized_edit_counts_are_separate(self):
        d = receipt('edit-results')
        for arm, groups, caught, weak, warm, cautious in (
                ('station', 9, 0, 9, 7, 3), ('splices', 72, 0, 34, 34, 20),
                ('development', 96, 36, 19, 19, 18), ('evaluation', 144, 51, 17, 17, 14)):
            score = d[arm]['edit']
            self.assertEqual((score['groups'], score['detected']), (groups, caught))
            self.assertEqual([score['added'][k] for k in ('weak', 'warm', 'cautious')], [weak, warm, cautious])
            for name in ('continuous',) if arm in ('station', 'splices') else ('before', 'after'):
                self.assertEqual(d[arm][name]['added']['warm'], 0)
        self.assertEqual(d['station']['continuous']['added']['weak'], 6)
        self.assertEqual(d['station']['edits_range']['dark'], [0., 0.])
        self.assertGreater(d['station']['edits_range']['corr'][0], .30)
        self.assertLess(d['station']['edits_range']['matches'][1], 1/6)
        dev, evaluation = d['development'], d['evaluation']
        self.assertFalse(set(dev['clips']) & set(evaluation['clips']))
        inputs = json.loads((HERE.parents[1] / 'inputs.json').read_bytes())['recordings']
        self.assertEqual(sorted(dev['clips'] + evaluation['clips']), sorted(inputs))
        for data, n, marked in ((dev, 64, 15), (evaluation, 96, 8)):
            self.assertEqual(data['distinct_edit_pairs'], n)
            self.assertEqual(data['distinct_detection']['warm']['endpoints'], marked)

    def test_repaired_and_unrepaired_camera_controls(self):
        d = receipt('edit-results')
        for h, changed, failures in [('720', (1, 6, 9), 1), ('1080', (2, 4, 0), 3)]:
            scene = d['coast' + h]
            for name in ('block', 'rails', 'slats'):
                self.assertEqual(scene[name]['continued_holds'], scene[name]['detected_phases'])
                for gap in ('2', '3', '4'):
                    self.assertEqual(scene[name][gap]['before'], scene[name][gap]['after'])
            for gap, n in zip(('2', '3', '4'), changed, strict=True):
                self.assertEqual(scene['clear'][gap]['better'], n)
                self.assertEqual(scene['clear'][gap]['worse'], 0)
            for name in ('challenge', 'coast'):
                self.assertEqual(d[name+h]['continuous']['added']['warm'], 0)
            self.assertEqual(d['challenge'+h]['continuous']['added']['weak'], failures)


class Shader(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.data = receipt('edit-effects')

    def test_pinned_control_replays_and_bypasses(self):
        saved = self.data.copy()
        pin = saved.pop('sha256')
        self.assertEqual(edit_review.digest(saved), pin)
        self.assertEqual(saved['modules'], edit_shader.MODULES)
        self.assertEqual(saved['tree'], edit_shader.TREE)
        for name in ('recordings', 'chain'):
            expected = json.loads((HERE.parent / (name + '.json')).read_bytes())
            self.assertEqual(saved[name]['changed'], 0)
            for k in ('frames', 'sha256'):
                self.assertEqual(saved[name][k], expected[k])
        for key, total, changed in [('cut', 37, 7), ('splice', 216, 34),
                                    ('development', 288, 19), ('evaluation', 432, 17)]:
            row = saved[key]
            self.assertEqual((row['groups'], row['bypass']), (total, total-changed))
            self.assertEqual(row['observed']['groups'], changed)
            for name, value in row['observed']['shader'].items():
                previous = row['observed']['gpu'][name]
                for field in ('rgb', 'bad_gradient', 'bad_temporal', 'severe'):
                    self.assertLess(value[field], previous[field])
                self.assertGreater(value['local']['introduced'], 0)
                self.assertGreater(value['local']['worse'], 0)

    def test_either_edit_time_can_defeat_a_simple_hold(self):
        p = self.data['splice']
        before, newer = p['observed']['gpu'], p['alternatives']['newer']
        self.assertLess(newer['early']['mae'], before['early']['mae'])
        self.assertGreater(newer['late']['mae'], before['late']['mae'])
        self.assertEqual(p['observed']['shader']['early']['losing_groups']['rgb'], 3)
        evals = self.data['evaluation']['observed']['shader']
        self.assertEqual([evals[k]['losing_groups']['bad_gradient'] for k in ('early', 'late')], [6, 5])

    def test_color_change_is_not_a_safe_edit_signal(self):
        hue = self.data['hue']
        for key, count in [('development', 9), ('evaluation', 8), ('cut', 0), ('splice', 10),
                           ('onset', 0), ('light', 0), ('tint', 7)]:
            self.assertEqual(hue[key]['broad'], count)
        self.assertEqual(hue['tint']['rgb']['losses'], 16)
        self.assertEqual(hue['tint']['bad_gradient']['losses'], 8)

    def test_negative_controls_are_material(self):
        for tag in ('held', 'scroll'):
            onset = self.data['onset'][tag]
            self.assertEqual((onset['pairs'], onset['changed'], onset['cautious']), (33, 12, 0))
            self.assertEqual(onset['rgb']['losses'], 19)
        contrast = self.data['light']['contrast']
        self.assertEqual((contrast['pairs'], contrast['changed'], contrast['cautious']), (12, 12, 12))
        self.assertEqual(contrast['severe']['after'] - contrast['severe']['before'], 696322)
        self.assertGreater(contrast['bad_temporal']['after'], contrast['bad_temporal']['before'])
        self.assertGreater(contrast['bad_gradient']['after'], contrast['bad_gradient']['before'])

    def test_real_leads_and_cold_offsets(self):
        for label, pairs, available in [('edit', 46, 20), ('continuous', 70, 50)]:
            row = self.data['offsets'][label]
            self.assertEqual((row['groups'], row['with_lead']), (pairs, available))
            self.assertEqual((row['cold_detected'], row['warm_detected']), (0, 0))
            changed = row['warm']
            self.assertEqual(changed['groups'], 20 if label == 'edit' else 0)
            self.assertEqual(row['cautious']['groups'], 12 if label == 'edit' else 0)
            self.assertEqual(changed['phases'], 39 if label == 'edit' else 0)
            for key in ('rgb', 'severe', 'bad_temporal', 'bad_gradient'):
                self.assertEqual(changed[key]['losses'], 0)


if __name__ == '__main__':
    unittest.main()
