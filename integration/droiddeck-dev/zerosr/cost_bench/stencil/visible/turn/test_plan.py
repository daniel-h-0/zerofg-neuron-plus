"""Recorded capacities, offscreen group timing and malformed schedule controls."""
import json
from pathlib import Path
import unittest

import plan_score as study
from continuation import margins


class Schedule(unittest.TestCase):
    def test_device_results(self):
        result = json.loads(Path(__file__).with_name('plan-device.json').read_text())
        self.assertEqual(result['manifest'], study.MANIFEST)
        for backend, routes in result['data'].items():
            for mode, trials in routes.items():
                fast = trials['fast']
                self.assertEqual(fast['current']['over'], 8)
                self.assertEqual(fast['drop']['over'], 0)
                self.assertEqual(fast['drop']['submitted'], ['1'*8]*2)
                self.assertEqual(fast['drop']['over_period'], 0)
                self.assertEqual(fast['current']['over_period'], 8 if mode == 'implicit' and backend == 'system' else 0)
                for arm in ('current', 'drop'):
                    self.assertEqual(trials['recovery'][arm]['under'], 6)
                for case, count in [('jitter30x4', 3), ('jitter40x3', 2), ('jitter40x4', 2)]:
                    cell = trials[case]['drop']
                    self.assertEqual(cell['capacity'], [str(count)*24]*2)
                    self.assertEqual(cell['groups'], 48)
                    if mode == 'implicit':
                        self.assertEqual(cell['submitted'], cell['capacity'])
                    else:
                        self.assertEqual(cell['past_first'], 0)
                        self.assertGreater(cell['missing'], 0)

    def test_pacing_trial_and_combination_preserve_distinct_mechanisms(self):
        for trial, expected in [('even', [19, 0]), ('join', [38, 29, 0])]:
            result = json.loads(Path(__file__).with_name(f'plan-{trial}.json').read_bytes())
            manifest, arms = study.RUNS[trial]
            self.assertEqual(result['manifest'], manifest)
            missing = {arm: 0 for arm in arms}
            for driver, routes in result['data'].items():
                for mode, trains in routes.items():
                    for arm in arms:
                        fast = trains['fast'][arm]
                        self.assertEqual(fast['over'], 8 if arm in ('current', 'even') else 0)
                        if arm == 'join':
                            self.assertEqual(fast['submitted'], ['1'*8]*2)
                            self.assertEqual(fast['over_period'], 0)
                            self.assertEqual(trains['recovery'][arm]['under'], 6)
                        for name, target in [('jitter30x4', 3), ('jitter40x4', 2), ('jitter40x3', 2)]:
                            cell = trains[name][arm]
                            self.assertEqual(cell['groups'], 48)
                            if mode == 'paced':
                                missing[arm] += cell['missing']
                                if arm in ('even', 'join'):
                                    self.assertEqual(cell['past_first'], 0)
                            if arm == 'join':
                                self.assertEqual(cell['submitted'], [str(target)*24]*2)
                                self.assertEqual(cell['capacity'], cell['submitted'])
                                self.assertEqual(cell['group_changes'], 0)
                                self.assertEqual(cell['over_period'], 0)
            self.assertEqual(list(missing.values()), expected)

    def test_continued_provenance_and_missing_ticks(self):
        base = Path(__file__).parent / 'continuation'
        trial = json.loads((base / 'paced.json').read_bytes())
        audit = json.loads((base / 'margins.json').read_bytes())
        self.assertEqual(trial['manifest'], study.RUNS['continued'][0])
        self.assertEqual(trial['manifest'], audit['manifest'])
        self.assertEqual(trial['sha256'], audit['results'])
        for driver, groups in audit['groups'].items():
            for arm, patterns in groups.items():
                total = patterns['all']
                self.assertEqual(total['after_first'], 0)
                self.assertEqual((total['groups'], total['below_target'], total['missing']), (192, 6, 12))
                rows = [e for e in audit['events'] if e[:2] == [driver, arm]]
                self.assertEqual(sum(len(e[6]) for e in rows), total['empty_ticks'])
                self.assertEqual(sum(bool(e[6]) for e in rows), total['gaps'])
                self.assertEqual(sorted((e[3], e[4], e[7]) for e in rows if e[7]),
                                 sorted([(4, n, 2) for n in (14, 15, 16)] * 2))
                series = trial['data'][driver]['paced']
                for key in study.PATTERNS:
                    record = series[key][arm]
                    self.assertEqual(record['over_period'], 0)
                    self.assertEqual(record['first_insert']['active'], 48)
                    self.assertEqual(record['first_insert']['missed'], 0)
                    self.assertEqual(record['past_next'], 2 if key == 'transition' and driver == 'system' else 0)
                if arm == 'arc':
                    self.assertEqual((total['empty_ticks'], total['below_lead']),
                                     (42, 43) if driver == 'system' else (37, 3))

    def test_nonempty_first_targets_and_clock_bounds(self):
        p = margins.PERIOD
        row = dict(ideal=3, slots=3, phases=(.4, .6, .8), first_ms=2*p, last_ms=5*p,
                   ready_ms=13, start_ms=1, interval=4*p)
        observed = margins.observe(row)
        self.assertEqual((observed['span'], observed['empty']), (5, [1]))
        self.assertAlmostEqual(observed['safe_first'], 3*p)
        self.assertAlmostEqual(observed['fence_first'], 2*p)
        self.assertRaises(ValueError, margins.observe, {**row, 'first_ms': 2.25*p})
        self.assertRaises(ValueError, margins.observe, row, row)
        stats = study.inserts([row, {**row, 'slots': 0, 'first_ms': .2}])
        self.assertEqual(stats['active'], 1)
        self.assertEqual(stats['missed'], 0)
        self.assertIsNone(study.inserts([{**row, 'slots': 0}])['slack_ms'])

    def test_shader_sets_are_distinct(self):
        modules = {'arc': dict(enumerate(range(5))), 'follow': dict(enumerate(range(5, 10))),
                   'fold': dict(enumerate(range(7, 14)))}
        self.assertEqual(study.shaders('system', 'current', modules, set()), '51d41dbc,51d41dbc,51d41dbc')
        selected = set(range(7, 14))
        self.assertNotEqual(study.shaders('system', 'arc', modules, selected),
                            study.shaders('turnip', 'arc', modules, selected))
        for seen in (set(), selected | {2}, selected | {6}, selected - {9}):
            self.assertRaises(ValueError, study.shaders, 'system', 'arc', modules, seen)

    def test_schedule_rejects_drift(self):
        rows = []
        for p in range(8):
            hz, jitter, mult, paced = study.schedule(p, 0)
            rows.append(dict(driver=8, period=0, a=0, b=1, hz=hz, jitter_us=jitter, mult=mult, paced=paced,
                             plan=1, slots=1, t1=.5, t2=0, t3=0, held=0, skipped=mult-2 if paced else 0,
                             start_ms=.1, record_ms=.5, ready_ms=2, gpu_ms=1, first_ms=4*paced, last_ms=8*paced,
                             p1='deadcafe', p2='00000000', p3='00000000', **{'pass': p}))
        self.assertEqual(len(study.collect(rows, 8, 1)), 8)
        for index, bad in [(1, {'jitter_us': 0}), (2, {'slots': 2}), (3, {'mult': 4}), (4, {'first_ms': 9}),
                           (5, {'t2': 1}), (6, {'p1': '00000000'}), (7, {'ready_ms': .2})]:
            trial = rows.copy()
            trial[index] = {**trial[index], **bad}
            with self.assertRaises(ValueError):
                study.collect(trial, 8, 1)


if __name__ == '__main__':
    unittest.main()
