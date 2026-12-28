"""A matching fence is a timing observation. Missing ticks stay missing."""
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

import refresh
import series
from test_panel import events


PERIOD = 8_333_333


def tick(n):
    return 1_000_000_000 + n * PERIOD


MODES = "M,40,1080,1920,120,200000,1140,1970\nM,44,800,600,60,80000,875,660\n"
TRACE = MODES + ''.join(f'R,{j},1,{100+n},{tick(n)},{tick(n)+5000},{tick(n)+5100}\n'
                       for n in range(10) for j in (40, 44))


def check(raw, period=PERIOD):
    def slot(n, delta=0, phase='real', status='unique_signal'):
        return dict(signal=tick(n)+delta, status=status, phase=phase)
    slots = [slot(2), slot(3, 13_588), slot(3, 388_000, 'mid'),
             slot(4, 290_000), slot(6, 500_000, status='shared_signal'),
             slot(7, -333_000, 'mid'), slot(8)]
    result = dict(start=tick(1), end=tick(8), modes={'3/1280x720/1920x1080': 1},
                  frames=[dict(slots=[x], flags=129, corrected=1) for x in slots])
    return refresh.join(raw, result, [v['signal'] for v in slots[:-1]], period)


class Refresh(unittest.TestCase):
    def test_unique_observation_on_both_clocks(self):
        data = check(TRACE)
        self.assertEqual((data['expected'], data['missing'], data['hz']), (10, 0, 120.0))
        self.assertEqual(data['phases']['real'], dict(
            slots=5, layer=3, bracketed=3, collision=1, single=2,
            within_0us=1, within_100us=1, within_250us=1, within_500us=2, within_1000us=2,
            opportunities_100us=1, corrected_100us=1, corrected_post_100us=1))
        self.assertEqual(data['phases']['mid']['within_500us'], 1)
        self.assertEqual(data['phases']['mid']['within_250us'], 0)
        self.assertLess(data['offset_ms']['min'], 0)

    def test_run_requires_every_phase_in_order_on_successive_hardware_ticks(self):
        def group(n, length=3, flags=153, corrected=1):
            phases = [f'generated_{i}' for i in range(1, length)] + ['real']
            return dict(slots=[dict(signal=n+i, phase=k, status='unique_signal')
                               for i, k in enumerate(phases)], flags=flags,
                        corrected=corrected, frame=1, producer=1)
        frames = [group(i * 3) for i in range(8)]
        counters = {i: i for i in range(24)}
        del counters[7]
        counters[9] -= 1
        counters[12], counters[13] = 13, 12
        frames[5]['slots'][1]['status'] = 'shared_signal'
        frames[6]['slots'][0]['phase'] = 'generated_2'
        frames[7]['flags'] &= ~1
        frames.extend([group(24, 2, flags=129), group(26, 1, corrected=0)])
        frames[-2]['producer'] = 2
        counters.update({24: 24, 25: 25, 26: 26})
        runs = refresh.runs(frames, counters)
        self.assertEqual(runs['3'], dict(attempts=6, complete=4, consecutive=2,
                         corrected=2, corrected_post=2, linked=1, linked_corrected=1,
                         linked_corrected_post=1, guarded_locked_corrected_post=1))
        self.assertEqual(runs['2']['linked_corrected_post'], 1)
        self.assertEqual(runs['2']['guarded_locked_corrected_post'], 0)
        self.assertEqual(runs['1']['corrected'], 0)
        self.assertEqual(runs['1'].get('linked', 0), 0)

    def test_join_attaches_the_correct_counter_to_each_phase(self):
        def phase(n, k):
            return dict(signal=tick(n), phase=k, status='unique_signal')
        def pair(first, end):
            return dict(flags=1, corrected=1,
                        slots=[phase(first, 'generated_1'), phase(end, 'real')])
        result = dict(start=tick(1), end=tick(8), modes={'5/1280x720/1920x1080': 1},
                      frames=[pair(1, 2), pair(3, 5), pair(6, 7)])
        ring = [tick(i) for i in (1, 2, 3, 5, 7)]
        r = refresh.join(TRACE, result, ring, PERIOD)
        self.assertEqual(r['runs_100us']['2'], dict(
            attempts=3, complete=2, consecutive=1, corrected=1, corrected_post=0))

    def test_cross_source_refresh_chains(self):
        def group(i, first, size=2):
            phases = [f'generated_{j}' for j in range(1, size)] + ['real']
            return dict(flags=153, corrected=1, frame=i, producer=i + 40, phase=i % 4,
                        slots=[dict(signal=first + j, phase=p, status='unique_signal')
                               for j, p in enumerate(phases)])
        confirmed = {i: i for i in range(100)}

        def collect(frames):
            chains = {}
            totals = refresh.runs(frames, confirmed, chains)
            self.assertEqual(totals, refresh.runs(frames, confirmed))
            for mult, fields in chains.items():
                for key, v in fields.items():
                    self.assertEqual(v['n'], totals[mult][key])
                    self.assertLessEqual(v['longest'], v['n'])
            return chains['2']

        guarded = 'guarded_locked_corrected_post'
        seq = [group(i, 2*i) for i in range(8)]
        self.assertEqual(collect(seq)[guarded], dict(n=8, segments=1, longest=8))
        # A repeated clock at the start of the second half splits two
        # otherwise coherent groups of four. The individual labels differ.
        for attr, value in [('producer', 44), ('producer', 0), ('phase', 2),
                            ('flags', 145), ('frame', 5)]:
            with self.subTest(attr=attr):
                frames = [*seq[:3], dict(seq[3], **{attr: value}), *seq[4:]]
                counts = collect(frames)
                self.assertEqual(counts[guarded]['longest'], 4)
                self.assertEqual(counts['corrected_post']['longest'], 8)
        for adj in [dict(flags=25), dict(corrected=0), dict(slots=[]),
                    dict(flags=152), group(3, 6, 1), group(3, 6, 3)]:
            counts = collect([*seq[:3], dict(seq[3], **adj), *seq[4:]])
            self.assertEqual(counts['corrected_post'], dict(n=7, segments=2, longest=4))
        gap = collect([*seq[:3], group(3, 7), group(4, 9)])
        self.assertEqual(gap['consecutive'], dict(n=5, segments=2, longest=3))
        stalled = collect([*seq[:3], dict(seq[3], producer=42), *seq[4:]])
        self.assertEqual(stalled[guarded], dict(n=8, segments=2, longest=5))
        # Even a missing draw with no display slots must split the streak.
        hide = collect([*seq[:3], dict(seq[3], slots=[]), *seq[3:]])
        self.assertEqual(hide['consecutive'], dict(n=8, segments=2, longest=5))

    def test_no_interpolation_across_holes_or_equidistant_ticks(self):
        hole = '\n'.join(x for x in TRACE.splitlines() if not x.startswith('R,40,1,107'))
        data = check(hole)
        self.assertEqual(data['missing'], 1)
        self.assertNotIn('single', data['phases']['mid'])
        rows, times = [(2,), (3,)], [50, 60]
        for t in (49, 55, 61):
            self.assertIsNone(refresh.nearest(rows, times, t))
        self.assertEqual(refresh.nearest(rows, times, 50), 0)

    def test_reject_regressions_ambiguous_display_and_truncation(self):
        for bad in (TRACE.replace('M,44,800,600,60,80000,875,660', 'M,44,1920,1080,120,200000,1970,1140'),
                    TRACE.replace('R,40,1,104', 'R,40,1,103'), TRACE.replace('R,44,1,102', 'R,44,0,102'),
                    TRACE.replace('M,40', 'M,41'), TRACE.replace('M,44', 'M,40'),
                    TRACE.replace(str(tick(4))+',', str(tick(4)+6000)+','),
                    MODES, TRACE+'1,,,', TRACE[:170], TRACE[:TRACE.index('R,40,1,108')]):
            with self.subTest(end=bad[-40:]), self.assertRaises(ValueError):
                check(bad)
        with self.assertRaisesRegex(ValueError, 'cadence'):
            check(TRACE, PERIOD*2)

    def test_series_requires_successful_complete_pair_and_hashes_both_files(self):
        with TemporaryDirectory() as tmp:
            root = Path(tmp)
            for name, text in dict(start='45', end='110', ring=(
                    'NAME droiddeck_wayland_game#12\nMARK 1\n18\n0 36 0\n0 72 0\n'
                    'MARK 2\n18\n0 72 0\n0 90 0\n0 126 0\nEND\n')).items():
                (root / name).write_text(text)
            (root / 'trace.csv').write_text(events())
            ret = root / 'clock.ret'
            ret.write_text('1')
            with self.assertRaisesRegex(ValueError, 'probe failed'):
                series.sample(root)
            ret.write_text('0')
            with self.assertRaises(FileNotFoundError):
                series.sample(root)
            (root / 'clock.csv').write_text(MODES.splitlines()[0]+'\n'+''.join(
                f'R,40,1,{i},{18*i},{18*i},{18*i+1}\n' for i in range(2, 8)))
            data = series.sample(root)
            self.assertEqual(data['refresh']['observed'], 6)
            self.assertEqual(data['refresh']['phases']['real']['within_0us'], 1)
            self.assertTrue({'clock.ret', 'clock.csv'} <= set(data['sha256']))


if __name__ == '__main__':
    unittest.main()
