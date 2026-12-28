"""Check the earlier-target claims against clock, first-insert and gap evidence."""
import json
from pathlib import Path
import sys
import unittest

HERE = Path(__file__).resolve().parent / 'continuation'
sys.path.insert(0, str(HERE))
import clock_audit
from available import LIMIT, STEP, plan


def read(name):
    return json.loads((HERE / (name + '.json')).read_bytes())


class EarlierTicks(unittest.TestCase):
    def test_control_matrix_and_repeat_window(self):
        data = read('clock-controls')
        for arm, expected in [('shorter', 920), ('guarded', 472)]:
            clock = data[arm]
            self.assertEqual(clock['class_sha256'], clock_audit.HEADERS[arm])
            matrix = clock['matrix']
            self.assertEqual(matrix['periods'] * matrix['rows'], 709632)
            self.assertEqual(matrix['changed'], expected)
            self.assertEqual(set(matrix) - {'rows', 'periods', 'changed', 'plans', 'events', 'all'},
                             {'jump', 'hitch'} if arm == 'guarded' else {'jump', 'hitch', 'break', 'wave'})
            self.assertFalse(matrix['all']['fewer'] or matrix['all']['later_first'])
            self.assertEqual(matrix['all']['early_real'], expected)
            self.assertEqual(matrix['all']['loses_lead'], 0)
            for label in ('first', 'repeat'):
                self.assertEqual(clock[label]['groups'], 204800 * (1 if label == 'first' else 5))
                self.assertEqual(clock[label]['lost_fence'], 0)
            self.assertEqual(clock['first']['lost_lead'], 0)
            self.assertEqual(clock['repeat']['lost_lead'], 0 if arm == 'guarded' else 11)
        safe = data['guarded']
        self.assertFalse(set(safe['repeat']['seeds']) & set(safe['fresh']['seeds']))
        self.assertEqual(sum(safe[k]['earlier'] for k in ('repeat', 'fresh')), 244785)
        for name in ('first', 'repeat', 'fresh'):
            result = safe[name]
            self.assertEqual(result['earlier'], result['early_real'])
            self.assertGreaterEqual(result['min_predicted_spare_ns'], STEP + STEP//2)
            for key in ('fewer', 'extra', 'later', 'late_real', 'lost_fence', 'lost_lead'):
                self.assertEqual(result[key], 0, (name, key))

    def test_real_timing_reconstruction(self):
        earlier = 0
        for name in ('continued', 'shorter'):
            data = read('clock-' + name)
            self.assertEqual(data['manifest'], plan.RUNS[name][0])
            for driver, observed in data['measured'].items():
                for arm, evidence in observed.items():
                    sample = evidence['all']
                    self.assertEqual((sample['groups'], sample['after_first']), (192, 0))
                    for rule in ('shorter', 'guarded'):
                        output = data[rule][driver][arm]
                        a, b = output['current'], output['trial']
                        for key in ('inserts', 'gaps', 'late', 'below_lead'):
                            self.assertEqual(a[key], b[key])
                        self.assertEqual(a['gaps'], sample['empty_ticks'])
                        self.assertEqual(a['below_lead'], sample['below_lead'])
                        changes = output['changes']
                        count = changes.get('first_lower', 0)
                        self.assertEqual(count, changes.get('last_lower', 0))
                        self.assertFalse(set(changes) & {'slots_lower', 'slots_higher', 'first_higher', 'last_higher'})
                        if count:
                            ticks = output['advanced']
                            self.assertEqual(sum(map(len, ticks['positions'].values())), count)
                            self.assertGreater(ticks['min_slack_ms'] * 1e6, LIMIT)
                            if rule == 'guarded':
                                self.assertGreaterEqual(ticks['min_first_ms'], 37.5)
                                earlier += count
                    active = data['shorter'][driver][arm]
                    measured = active['trial'] if name == 'shorter' and arm == 'arc' else active['current']
                    self.assertEqual(measured['fast_first_ms'], evidence['fast']['first_ms'])
                    self.assertEqual(measured['fast_last_ms'], evidence['fast']['target_ms'])
        self.assertEqual(earlier, 74)

    def test_guarded_device_clock(self):
        for name, expected in [('guarded', (8, 0, 0, 8)), ('aligned', (16, 16, 16, 16))]:
            data = read('clock-' + name)
            self.assertEqual(data['manifest'], plan.RUNS[name][0])
            advanced = []
            for driver in ('system', 'turnip'):
                for arm in ('current', 'arc'):
                    seen = data['measured'][driver][arm]
                    run = data['guarded'][driver][arm]
                    before, after = run['current'], run['trial']
                    counts = run['changes']
                    n = counts.get('first_lower', 0)
                    advanced.append(n)
                    self.assertEqual(n, counts.get('last_lower', 0))
                    self.assertEqual(before['held'] - after['held'], n)
                    self.assertEqual(seen['all']['groups'], 192)
                    self.assertEqual(seen['all']['after_first'], 0)
                    self.assertEqual(seen['all']['missing'] + after['inserts'], 448)
                    self.assertEqual(after['below_lead'], seen['all']['below_lead'])
                    self.assertEqual(after['gaps'], seen['all']['empty_ticks'])
                    for key in ('gaps', 'inserts', 'late', 'below_lead'):
                        self.assertEqual(before[key], after[key])
                    live = before if arm == 'current' else after
                    self.assertEqual(live['fast_first_ms'], seen['fast']['first_ms'])
                    self.assertEqual(live['fast_last_ms'], seen['fast']['target_ms'])
                    if n:
                        a = run['advanced']
                        self.assertEqual(sum(map(len, a['positions'].values())), n)
                        self.assertTrue(all(x == list(range(6, 14)) for x in a['positions'].values()))
                        self.assertGreaterEqual(a['min_first_ms'], 37.5)
                        self.assertGreater(a['min_slack_ms'], 28)
                    if name == 'aligned':
                        for k in ('fast_first_ms', 'fast_last_ms'):
                            self.assertAlmostEqual(before[k] - after[k], STEP / 1e6, places=3)
            self.assertEqual(tuple(advanced), expected)
        offsets = data['offsets_ns']
        self.assertEqual(len(offsets), 8)
        self.assertTrue(all(1250000 <= t < 1400000 for t in offsets.values()))

    def test_unsupplied_periods_remain_visible(self):
        device = read('clock-shorter')['measured']
        self.assertEqual(device['system']['current']['all']['missing'], 14)
        for driver in device:
            active = device[driver]['arc']
            self.assertEqual(active['all']['missing'], 12)
            self.assertEqual(active['trains']['transition']['past_next'], int(driver == 'system'))
            for plan_text in active['trains']['transition']['submitted']:
                self.assertEqual(plan_text, '333333111111111113333333')


if __name__ == '__main__':
    unittest.main()
