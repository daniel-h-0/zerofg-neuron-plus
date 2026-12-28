"""Make the published game comparisons checkable without any game data."""

import json
from pathlib import Path
import unittest

import delivery_table


MEASUREMENTS = Path(__file__).resolve().parents[2] / 'measurements'


class RecordedJoin(unittest.TestCase):
    def test_delivered_subsets(self):
        files = sorted((MEASUREMENTS / 'evidence').glob('game-pair-*.json'))
        self.assertTrue(files)
        for path in files:
            series = json.loads(path.read_bytes())
            self.assertRegex(series['series_sha256'], r'^[0-9a-f]{64}$')
            for k, rev in series['build'].items():
                length = 40 if k in ('baseCommit', 'candidate', 'panel') else 64
                self.assertRegex(rev, f'^[0-9a-f]{{{length}}}$')
            seen = set()
            for window in series['windows']:
                with self.subTest(receipt=path.name, window=window['name']):
                    self.assertNotIn(window['name'], seen)
                    seen.add(window['name'])
                    c, j, r = (window[k] for k in ('counts', 'joint', 'requested'))
                    self.assertEqual(c['opportunities'], j['opportunities'])
                    self.assertLessEqual(j['exact'], j['opportunities'])
                    self.assertLessEqual(j['corrected'], min(c['corrected'], j['exact']))
                    self.assertLessEqual(j['both'], min(j['motion'], j['corrected']))
                    self.assertLessEqual(j.get('linked_both', 0), j['both'])
                    self.assertLessEqual(j.get('guarded_locked', 0), j['unique_labels'])
                    self.assertLessEqual(j['unique_labels'], j['exact'])
                    self.assertLessEqual(j['motion'], c.get('post_motion_recorded', 0))
                    if 'source_runs' in window:
                        h = window['source_runs']
                        self.assertEqual(h['new'], j['opportunities'])
                        self.assertEqual(h['new'], sum(h.get(k, 0) for k in (
                            'start', 'next', 'skip', 'unlabelled', 'nonincreasing', 'phase_change')))
                        self.assertLessEqual(h.get('skip_one', 0), h.get('skip', 0))
                        self.assertLessEqual(h.get('motion_with_four_locked', 0),
                                             min(h.get('four_locked', 0), h['motion']))
                        self.assertLessEqual(h.get('four_locked', 0), h.get('last_four', 0))
                        self.assertLessEqual(h['motion'], c.get('post_motion_recorded', 0))
                    self.assertEqual(r['source'] * r['mult'], 120)
                    if not r['post']:
                        self.assertEqual(j['motion'], 0)
                    self.assertEqual(sum(v.get('layer_exact', 0) for v in window['phases'].values()),
                                     c['layer_exact'])
                    self.assertEqual(window['phases']['real']['layer_exact'], j['layer_reals'])
                    engines = window['engines']
                    if 'native_blit' in r or 'native_exchange' in r:
                        self.assertEqual(r['generation'], 'neuron')
                        worker = engines.get('neuron', {})
                        self.assertLessEqual(worker.get('queued_success', 0),
                                             worker.get('queued_attempts', 0))
                        self.assertLessEqual(worker.get('real_exchanged', 0),
                                             min(worker.get('real_compatible', 0),
                                                 worker.get('real_requested', 0)))
                    self.assertLessEqual(set(engines), {'neuron', 'gpu', 'missing', 'unbound'})
                    def total(k):
                        return sum(v.get(k, 0) for v in engines.values())
                    self.assertEqual(total('groups'), c.get('groups', 0))
                    self.assertEqual(total('with_real'), c.get('composition_real', 0))
                    self.assertEqual(total('placed'), c.get('placed_extras', 0))
                    self.assertEqual(total('queued'), c.get('queued', 0))
                    self.assertEqual(total('trimmed'), c.get('group_cut', 0))
                    self.assertEqual(total('real_exact'), j['layer_reals'])
                    self.assertEqual(total('real_exact') + total('generated_exact'), c['layer_exact'])
                    self.assertGreaterEqual(window['signal_gaps_over_1_5_period'], 0)
                    self.assertLess(window['signal_gaps_over_1_5_period'], c['unique_signal'])
                    self.assertAlmostEqual(window['unique_per_second'],
                                           c['unique_signal'] / window['seconds'], delta=.0001)
                    self.assertNotIn('frames', window)
                    self.assertNotIn('start', window)
                    for sensor in ('thermal', 'power'):
                        self.assertFalse({'start', 'end', 'bounds_s', 'battery_pct'}
                                         .intersection(window.get(sensor, {})))
                    if 'thermal' in window:
                        self.assertNotIn('power', window)
                        self.assertGreater(window['thermal']['nonzero_battery_readings'], 0)
                        self.assertNotIn('usb_mean_w', window['thermal'])
                    if 'refresh' in window:
                        clock = window['refresh']
                        self.assertEqual(clock['observed'] + clock['missing'], clock['expected'])
                        self.assertTrue({'clock.ret', 'clock.csv'} <= set(window['sha256']))
                        self.assertLessEqual(sum(t.get('within_100us', 0)
                                                 for t in clock['phases'].values()), clock['observed'])
                        totals = {}
                        for size, run in clock['runs_100us'].items():
                            self.assertIn(size, {'1', '2', '3', '4'})
                            if 'chains_100us' in clock:
                                spans = clock['chains_100us'].get(size, {})
                                for key in ('consecutive', 'corrected', 'corrected_post',
                                            'guarded_locked_corrected_post'):
                                    self.assertEqual(spans.get(key, {}).get('n', 0), run.get(key, 0))
                                    if key in spans:
                                        span = spans[key]
                                        self.assertLessEqual(1, span['segments'])
                                        self.assertLessEqual(span['longest'] + span['segments'] - 1, span['n'])
                                        self.assertLessEqual(span['n'], span['longest'] * span['segments'])
                            for k, value in run.items():
                                totals[k] = totals.get(k, 0) + value
                            for chain in (('attempts', 'complete', 'consecutive', 'corrected',
                                           'corrected_post', 'linked_corrected_post',
                                           'guarded_locked_corrected_post'),
                                          ('consecutive', 'linked', 'linked_corrected',
                                           'linked_corrected_post')):
                                for before, after in zip(chain, chain[1:]):
                                    self.assertLessEqual(run.get(after, 0), run.get(before, 0))
                        for subset, total in [('attempts', 'opportunities'), ('complete', 'exact'),
                                              ('corrected', 'corrected'), ('corrected_post', 'both')]:
                            self.assertLessEqual(totals.get(subset, 0), j[total])
                    for key in ('trace.csv', 'frames', 'ring', 'compositor_config', 'jitter_config'):
                        self.assertRegex(window['sha256'][key], r'^[0-9a-f]{64}$')

    def test_display_rows(self):
        page = (MEASUREMENTS / 'GAME_CHAIN.md').read_text()
        for path in (MEASUREMENTS / 'evidence').glob('game-pair-*.json'):
            number = int(path.stem.rsplit('-', 1)[1])
            if number < 40:
                continue
            data = json.loads(path.read_bytes())
            section = page.split(f'private build {number}\n')[1].split('\n## ')[0]
            rows = [line for line in section.splitlines() if line.startswith('| ')]
            names = [line.split('|')[1].strip() for line in rows[2:]]
            self.assertTrue(names, number)
            self.assertEqual(rows, list(delivery_table.table(data['windows'], names)))
            self.assertIn(data['build']['candidate'][:12], section)

    def test_runtime_limiter_and_producer_wait_are_independent(self):
        data = json.loads((MEASUREMENTS / 'evidence/game-pair-60.json').read_bytes())
        window = data['windows'][0]
        r = window['requested']
        self.assertEqual(r['runtime_limit'], r['source'])
        self.assertNotIn('game cap', delivery_table.row(window))
        r['runtime_limit'] = 0
        self.assertIn('game cap off', delivery_table.row(window))
        self.assertNotIn('free', delivery_table.row(window))
        r.update(runtime_limit=30, queue_us=0)
        self.assertIn('free + game cap 30', delivery_table.row(window))
        del r['runtime_limit']
        self.assertNotIn('game cap', delivery_table.row(window))

    def test_copy_request_is_distinct_from_delivery(self):
        data = json.loads((MEASUREMENTS / 'evidence/game-pair-56.json').read_bytes())
        window = data['windows'][0]
        r = window['requested']
        for mode, label in (('ready', 'ring + ready'), ('1', 'linear + exchange')):
            r.update(native_exchange=mode, native_blit=int(mode == '1'))
            self.assertIn(label, delivery_table.row(window))
        r['generation'] = 'gpu'
        with self.assertRaisesRegex(ValueError, 'blit'):
            delivery_table.row(window)
        r.pop('native_blit')
        with self.assertRaisesRegex(ValueError, 'exchange'):
            delivery_table.row(window)

    def test_gpu_grid_label_clock(self):
        series = json.loads((MEASUREMENTS / 'evidence/game-pair-56.json').read_bytes())
        rows = {w['name']: w for w in series['windows']}
        picked = [rows[k] for k in ('guard40', 'bind40', 'qpost40')]
        header, _, a, b, c = list(delivery_table.table(picked, []))
        self.assertIn('Label ms', header)
        self.assertTrue(a.endswith('| — |'))
        self.assertTrue(b.endswith('| 135.6 |'))
        self.assertTrue(c.endswith('| 174.3 |'))
        self.assertEqual(rows['guard40']['joint']['unique_labels'], 0)
        self.assertEqual(rows['bind40']['joint']['unique_labels'], 983)
        self.assertEqual(rows['guard60']['counts']['producer_link'], 1040)
        self.assertEqual(rows['guard60']['joint']['unique_labels'], 1038)
        other = json.loads((MEASUREMENTS / 'evidence/game-pair-54.json').read_bytes())
        with self.assertRaisesRegex(ValueError, 'clock origin'):
            list(delivery_table.table([picked[1], other['windows'][0]], []))

    def test_guarded_30(self):
        series = json.loads((MEASUREMENTS / 'evidence/game-pair-42.json').read_bytes())
        self.assertEqual(len(series['windows']), 31)
        w = next(t for t in series['windows'] if t['name'] == 'tsteady30')
        self.assertEqual(w['requested']['runtime_limit'], 30)
        self.assertEqual(w['joint']['opportunities'], 1584)
        self.assertEqual(w['joint']['linked_both'], 1584)
        self.assertEqual(w['engines']['neuron']['trimmed'], 1)
        clock = w['refresh']
        self.assertEqual(clock['missing'], 0)
        self.assertEqual(sum(p['within_100us'] for k, p in clock['phases'].items()
                             if k.startswith('generated_')), 4751)
        self.assertEqual(clock['runs_100us']['4']['guarded_locked_corrected_post'], 1583)

    def test_reduced_cadence(self):
        page = (MEASUREMENTS / 'GAME_CHAIN.md').read_text()
        for number, long_count, intervals in ((36, 6379, 78225), (38, 11747, 184324)):
            rec = json.loads((MEASUREMENTS / f'evidence/game-pair-{number}.json').read_bytes())
            rows = {e['name']: e for e in rec['windows']}
            self.assertEqual({e['period_ns'] for e in rows.values()}, {8333333})
            self.assertEqual(sum(e['signal_gaps_over_1_5_period'] for e in rows.values()), long_count)
            self.assertEqual(sum(e['counts']['unique_signal'] - 1 for e in rows.values()), intervals)
            self.assertIn(f'{long_count:,} in {intervals:,} intervals', ' '.join(page.split()))
        section = page.split('### Presentation intervals\n', 1)[1].split('## 27 December', 1)[0]
        keys = 'normal early current parallel a2b3c a2b3p two fixed60 fixed30 fixedguard'.split()
        table = [line for line in section.splitlines() if line.startswith('| ')][1:]
        expected = []
        for key in keys:
            row = rows[key]
            data = row['ms']['between_unique_signals']
            self.assertEqual(data['n'], row['counts']['unique_signal'] - 1)
            expected.append(f"| {key} | {row['signal_gaps_over_1_5_period']:,}/{data['n']:,} "
                            f"| {data['p99']:.2f} | {data['worst']:.2f} |")
        self.assertEqual(table, expected)

    def test_matched_caps_and_guard(self):
        rec = json.loads((MEASUREMENTS / 'evidence/game-pair-38.json').read_bytes())
        rows = {e['name']: e for e in rec['windows']}
        self.assertEqual(len(rows), 60)
        page = (MEASUREMENTS / 'GAME_CHAIN.md').read_text()
        page = page.split('private build 38\n', 1)[1].split('private build 36\n', 1)[0]
        self.assertIn(f"{sum(e['seconds'] for e in rows.values()):,.1f} seconds", page)
        self.assertIn(rec['build']['candidate'][:12], page)
        page = page.split('### Presentation intervals\n', 1)[0]
        for key, row in rows.items():
            cfg, c = row['requested'], row['counts']
            self.assertEqual(cfg['source'] * cfg['mult'], 120)
            self.assertIn(cfg['runtime_limit'], (0, 30, 40, 60))
            self.assertEqual(c['guarded'], c['draws'] * cfg['tagged'])
            if cfg['schedule'] in ('current', 'parallel'):
                counts = row['contention']['counts']
                self.assertEqual(counts['folds'], c['current_fold'])
                self.assertLessEqual(counts.get('late_with_overlap', 0), counts.get('late', 0))
        for left, right in [('tpm4', 'clean4'), ('final40', 'guard40'), ('a2b3c', 'repeat'),
                            ('free40', 'free30'), ('a2b4c4', 'fixed30')]:
            for field in ('jitter_config', 'compositor_config'):
                self.assertEqual(rows[left]['sha256'][field], rows[right]['sha256'][field], (left, right))
        self.assertEqual(rows['tpm4']['counts']['producer_link'], 0)
        self.assertEqual(rows['final40']['counts']['producer_link'], 0)
        self.assertEqual(rows['fixedguard']['joint']['guarded_locked'], 764)
        checked = set()
        for line in page.splitlines():
            if not line.startswith('| ') or line.startswith('| Window |'):
                continue
            key = line.split('|')[1].strip()
            self.assertNotIn(key, checked)
            checked.add(key)
            e = rows[key]
            c, j, r = (e[k] for k in ('counts', 'joint', 'requested'))
            age = e['ms'].get('sample_to_signal_real', {}).get('p50')
            expected = [key, str(r['runtime_limit'] or 'off'), f"{c['opportunities'] / e['seconds']:.2f}",
                        f"{c['corrected']:,}/{c['opportunities']:,}", f"{j['corrected']:,}",
                        str(e['worst_correction_gap']), f"{e['unique_per_second']:.2f}",
                        f"{age:.1f}" if age else '—', f"{e['power']['usb_mean_w']:.2f}"]
            self.assertEqual(line, '| ' + ' | '.join(expected) + ' |', key)
        self.assertEqual(len(checked), 38)

    def test_original_tables(self):
        record = json.loads((MEASUREMENTS / 'evidence/game-pair-36.json').read_bytes())
        lookup = {e['name']: e for e in record['windows']}
        page = (MEASUREMENTS / 'GAME_CHAIN.md').read_text()
        for group, names in enumerate(('normal early current parallel back four e4 c4 p4 two',
                                       'knots ke pm pe pm4 pm2 beforepan pan')):
            for key in names.split():
                e = lookup[key]
                c, j, r = (e[k] for k in ('counts', 'joint', 'requested'))
                values = [f"{c['corrected']:,}/{c['opportunities']:,}", f"{j['corrected']:,}"]
                if group:
                    values += [f'{j[k]:,}' if r['post'] else '—' for k in ('motion', 'both')]
                values += [str(e['worst_correction_gap']), f"{e['unique_per_second']:.2f}"]
                if not group:
                    values += [f"{e['ms']['sample_to_signal_real']['p50']:.1f}"]
                self.assertIn('| ' + ' | '.join(values) + ' |', page, key)


if __name__ == '__main__':
    unittest.main()
