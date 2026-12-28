"""Offline checks for the protected route, replay order, fingerprint and cost accounting."""
import unittest
import json
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from cache_report import DRIVERS, score, digest, MANIFEST  # noqa: E402
from first_report import scene  # noqa: E402
from first_matrix import OPTIONS  # noqa: E402
import reload_report  # noqa: E402
import policy_report  # noqa: E402
import fg_probe  # noqa: E402
import fg_report  # noqa: E402
import reload_probe  # noqa: E402


def fake(driver, saved=120):
    dev, version = DRIVERS[driver]
    rounds = 1 if driver == 'host' else 5
    for i in range(-1, rounds * 5):
        r, index = (-1, -1) if i < 0 else divmod(i, 5)
        mode = 1 if i < 0 else (index + 2 * r) % 5
        staged = mode >= 3
        present = mode in (1, 2, 4)
        row = dict(round=r, rank=index, mode=mode, driver=dev, version=version or 0, height=720,
                   joined=int(driver != 'host'), loaded=int(bool(saved) and mode in (2, 4)), persisted=saved,
                   middle_crc=1, phases_crc=2, gpu_mid=1, gpu_phases=2, save_ns=7)
        for step, count in (('create', 0), ('resize', 14), ('prepare', 3 if staged else 0),
                            ('middle', 0 if staged else 2), ('phases', 0 if staged else 1)):
            row[step + '_ns'] = 0 if step == 'prepare' and not staged else 1_000_000 * (count + 1)
            row[step + '_pipelines'] = count
            row[step + '_compile_ns'] = count * 1_000_000
            row[step + '_cached'] = count * int(present)
        yield row


class CacheReplay(unittest.TestCase):
    def test_reload_processes_order_persistence_and_hot_calls(self):
        self.assertIn('JSR_CACHE_SYSTEM', reload_probe.previous_provider())
        self.assertEqual(digest(Path(__file__).with_name('reload.sha256')), reload_report.MANIFEST)
        for driver, (identity, version) in DRIVERS.items():
            host = driver == 'host'
            active = driver != 'turnip'
            size = 160 if active else 0
            trials = []
            for cycle in range(-1, 2 if host else 4):
                rows = []
                for i in range(2 if cycle < 0 else (5 if host else 14)):
                    count = [2, 1, 0][min(i, 2)]
                    factor = (2, 4)[i] if i < 2 else 2 + (i - 2) % 3
                    for rank in (0, 1):
                        arm = rank ^ (max(cycle, 0) % 2) ^ (i % 2)
                        loaded = int(cycle >= 0 and active)
                        rows.append(dict(pid=193+cycle, driver=identity, version=version or 0, height=720,
                                         round=cycle, frame=i, factor=factor, rank=rank, arm=arm,
                                         before=loaded*size, loaded=loaded, setup_ns=(8-arm*loaded)*1_000_000,
                                         setup_n=14, record_ns=500_000, compile_n=count,
                                         cached=count if arm and active else 0, gpu_ms=3.0+rank, crc=i*2))
                trials.append((rows, size))
            result = reload_report.score(trials, driver, 720)
            self.assertEqual(result['reload_ms']['paired_ms'], -int(active))
            self.assertEqual(result['empty_ms']['paired_ms'], 0)
            for value in result['steady_gpu_ms'].values():
                self.assertEqual(value['count'], 2 if host else 16)
                self.assertEqual(value['paired_ms'], 0)
                self.assertEqual(value['off_first_ms'], 1)
                self.assertEqual(value['system_first_ms'], -1)
            with self.assertRaises(ValueError):
                reload_report.score(trials[1:], driver, 720)
            for key in ('pid', 'frame', 'arm', 'factor', 'driver', 'before', 'loaded', 'setup_n',
                        'setup_ns', 'compile_n', 'cached', 'crc', 'gpu_ms'):
                last = trials[-1][0][-1]
                previous = last[key]
                last[key] = previous + 1 if key != 'gpu_ms' else float('nan')
                with self.subTest(driver=driver, field=key), self.assertRaises(ValueError):
                    reload_report.score(trials, driver, 720)
                last[key] = previous

    def test_first_renderer_policy_controls(self):
        self.assertEqual(digest(Path(__file__).with_name('policy.sha256')), policy_report.MANIFEST)
        trials = []
        for index, mode in enumerate([1, 0, 1, 2, 1, 2, 0, 2, 0, 1]):
            rows = []
            for i, factor in enumerate((2, 4, 2, 3, 4, 2, 3, 4)):
                n = 2 if not i else int(i == 1)
                rows.append(dict(mode=mode, frame=i, factor=factor, pid=55+index, driver=18,
                                 version=109457507, height=720, setup_ns=(12-mode)*1_000_000, setup_n=14,
                                 gpu_ms=3, record_ns=500_000, compile_n=n,
                                 cached=n if mode else 0, crc=i, loaded=int(mode == 2),
                                 before=0 if mode == 1 else 99))
            trials.append((rows, 99, 2000))
        report = policy_report.score(trials, 'turnip', 720)
        self.assertEqual(report['off']['combined_trials'], [13]*3)
        self.assertEqual(report['empty']['combined_trials'], [12]*3)
        self.assertEqual(report['restored']['combined_trials'], [11]*3)
        for key in ('frame', 'pid', 'height', 'version', 'loaded', 'before', 'crc',
                    'compile_n', 'cached', 'mode', 'setup_ns'):
            victim = trials[3][0][0]
            victim[key] += 1
            with self.subTest(field=key), self.assertRaises(ValueError):
                policy_report.score(trials, 'turnip', 720)
            victim[key] -= 1
        with self.assertRaises(ValueError):
            policy_report.score(trials[1:], 'turnip', 720)

    def test_fg_switch_uses_both_independent_files(self):
        self.assertIn('JSR_CACHE_FG', fg_probe.provider())
        self.assertEqual(digest(Path(__file__).with_name('fg.sha256')), fg_report.MANIFEST)
        state = {}
        fg_report.files('saved=120 ns=20 prior=0 digest=17 peer=0 peer_digest=0 turnip=0', state, 'system', 1)
        fg_report.files('saved=150 ns=17 prior=0 digest=42 peer=120 peer_digest=17 turnip=1', state, 'turnip', 1)
        good = 'saved=120 ns=1 prior=17 digest=17 peer=150 peer_digest=42 turnip=0'
        self.assertEqual(fg_report.files(good, state, 'system', 2), (120, 1, 150))
        for mode, field in ((0, 'digest=17'), (0, 'saved=120'), (2, 'prior=17'), (2, 'peer=150'),
                            (2, 'peer_digest=42'), (2, 'turnip=0')):
            with self.subTest(field=field), self.assertRaises(ValueError):
                fg_report.files(good.replace(field, field + '9'), state.copy(), 'system', mode)
        with self.assertRaises(ValueError):
            fg_report.files(good, state, 'system', 1)
        self.assertEqual(state, {'system': (120, 17), 'turnip': (150, 42)})

    def test_policy_receipt(self):
        report = Path(__file__).with_name('policy-results.json')
        self.assertEqual(digest(report), 'b029e9351a6144522d9a0de39af4612e0e76da474f400c9ccc77849be3f7083c')
        cells = json.loads(report.read_text())
        self.assertEqual([(r['driver'], r['height']) for r in cells],
                         [(d, h) for d in ('system', 'turnip') for h in (720, 1080)])
        for r in cells:
            self.assertEqual(len(r['sha256']), 10)
            self.assertEqual(len(r['fingerprints']), 8)
            self.assertEqual(r['files'], [252148 if r['driver'] == 'system' else 175149] * 10)
            for mode in ('off', 'empty'):
                self.assertLess(max(r['restored']['combined_trials']), min(r[mode]['combined_trials']))

    def test_independent_driver_receipts(self):
        root = Path(__file__).resolve().parent
        previous = {(r['driver'], r['height']): r['fingerprints']
                    for r in json.loads((root / 'policy-results.json').read_bytes())}
        for name, pin in (
            ('center-results.json', '897f5edcb2117af212fb37921452d86f330b818d4896602186ec2543487f58f4'),
            ('fg-results.json', '5f8d55eace55be2d47380e4c57a2d3415046f57db06a57748e40fc4b3737e8f4'),
        ):
            report = root / name
            self.assertEqual(digest(report), pin)
            rows = json.loads(report.read_text())
            self.assertEqual(len(rows), 4)
            sizes = {(r['driver'], r['height']): r['files'][0] for r in rows}
            self.assertEqual(set(sizes), set(previous))
            for r in rows:
                key = r['driver'], r['height']
                self.assertEqual(len(r['sha256']), 10)
                self.assertEqual(r['fingerprints'], previous[key])
                self.assertEqual(r['files'], [sizes[key]] * 10)
                first = (r['height'] == 720) == (r['driver'] == 'system')
                peer = 'turnip' if r['driver'] == 'system' else 'system'
                size = sizes[peer, r['height']]
                self.assertEqual(r['peer_bytes'], [0 if first and policy_report.order(i) == 1 else size
                                                   for i in range(-1, 9)])
                for mode in ('off', 'empty'):
                    self.assertLess(max(r['restored']['combined_trials']), min(r[mode]['combined_trials']))

    def test_recorded_process_controls(self):
        report = Path(__file__).with_name('reload-results.json')
        self.assertEqual(digest(report), 'a5bfcbbd33f093d078ee9bfb78e4d2b088b3aeded5cf5f7427edcb52573abae8')
        cells = json.loads(report.read_text())
        self.assertEqual([(r['driver'], r['height']) for r in cells],
                         [(d, h) for d in ('system', 'turnip') for h in (720, 1080)])
        for r in cells:
            self.assertEqual(len(r['sha256']), 5)
            self.assertEqual(r['file_bytes'], [252148 if r['driver'] == 'system' else 0] * 5)
            self.assertEqual(r['reload_ms']['count'], 4)
            if r['driver'] == 'system':
                self.assertEqual(r['reload_ms']['faster'], 4)
            else:
                self.assertLess(r['setup_ms']['off_first_ms'], 0)
                self.assertGreater(r['setup_ms']['system_first_ms'], 0)
            for n in ('2', '3', '4'):
                self.assertEqual(r['steady_gpu_ms'][n]['count'], 16)
                self.assertEqual(r['steady_record_ms'][n]['count'], 16)

    def test_recorded_routes_and_receipts(self):
        root = Path(__file__).resolve().parent
        self.assertEqual(digest(root / 'cache.sha256'), MANIFEST)
        for file, sha in (
            ('cache-results', 'bc51a144bdeba4127486f6f10fa07d5a9e6cecd65a502cfc2e56068c809fa371'),
            ('first-results', '0f7a55b2503f5beeca608dc1ab12b976a8da000c757d598b42e93f78676b2145'),
            ('first-matrix', '18a8bdf827adbb1a9b4858af8a586b4c84cad484cd1ed50e9a9bab4d17f1e73f'),
        ):
            path = root / (file + '.json')
            self.assertEqual(digest(path), sha)
            rows = json.loads(path.read_text())
            if file == 'first-matrix':
                self.assertEqual([(r['height'], r['option']) for r in rows],
                                 [(h, o) for h in (720, 1080) for o in OPTIONS])
                for r in rows:
                    self.assertEqual((r['pairs'], r['phases']), (8, 16))
                    selected = r['option'] in ('base', 'GPU_IDENTITY=2', 'GPU_CROP=1',
                                               'GPU_TRANSFER=1', 'GPU_PACKED=1')
                    self.assertEqual(r['joined'], selected)
                    self.assertEqual(r['setup'][0] - r['setup'][1],
                                     int(selected and r['option'] != 'GPU_CROP=1'))
            else:
                self.assertEqual([(r['driver'], r['height'], r['rounds']) for r in rows],
                                 [(d, h, 5 if file == 'cache-results' else 6)
                                  for d in ('system', 'turnip') for h in (720, 1080)])

    def test_prewarm_counts_the_work_moved_earlier(self):
        for name in DRIVERS:
            for saved in (0, 120):
                result = score(list(fake(name, saved)), name, 720)
                self.assertEqual(result['persisted'], saved)
                costs = result['median_ms']
                self.assertEqual(costs['off']['driver'], 17)
                self.assertLess(costs['abort']['middle'], costs['off']['middle'])
                self.assertGreater(costs['abort']['combined'], costs['off']['combined'])

    def test_direct_and_transfer_order_are_accounted_separately(self):
        # Illustrate how deferring the packed middle saves time on direct
        # RGBA8 and can cost the opposite amount on a transfer-first input.
        scenarios = []
        for index in range(6):
            for reverse in (0, 1):
                first = (index + reverse) % 2
                for rank in (0, 1):
                    arm = first ^ rank
                    row = dict(driver=8, version=2150252597, height=720, round=index, arm=arm,
                               trial_first=first, transfer_first=reverse, setup_n=14-arm, setup_ns=20_000_000,
                               setup_compile_ns=17_000_000)
                    for i, count in enumerate(([0, 1, 2, 1] if arm ^ reverse else [2, 1, 0, 1])):
                        step = f'step{i}_'
                        row.update({step + 'n': count, step + 'compile_ns': count * 2_000_000,
                                    step + 'ns': count * 2_000_000 + 1_000, step + 'ms': 7,
                                    step + 'crc': 41 + i, step + 'calls': 26 if i % 2 else 10})
                    scenarios.append(row)
        result = scene(scenarios, 'system', 720)
        self.assertEqual(result['direct']['through_middle']['paired_ms'], -4)
        self.assertEqual(result['transfer']['through_middle']['paired_ms'], 4)
        self.assertEqual(result['direct']['through_switch']['paired_ms'], 0)
        for key in ('step1_n', 'step2_crc', 'trial_first', 'setup_n', 'step3_calls'):
            wrong = [dict(r) for r in scenarios]
            wrong[7][key] += 1
            with self.subTest(key=key), self.assertRaises(ValueError):
                scene(wrong, 'system', 720)

    def test_refuse_incomplete_ambiguous_or_wrong_output(self):
        rows = list(fake('system'))
        with self.assertRaises(ValueError):
            score(rows[1:], 'system', 720)
        for key in ('rank', 'driver', 'joined', 'middle_crc', 'version', 'middle_pipelines',
                    'resize_cached', 'persisted', 'loaded', 'middle_ns'):
            samples = [dict(row) for row in rows]
            samples[-1][key] += 1
            if key == 'middle_ns':
                samples[-1][key] = 0
            with self.subTest(key=key), self.assertRaises(ValueError):
                score(samples, 'system', 720)


if __name__ == '__main__':
    unittest.main()
