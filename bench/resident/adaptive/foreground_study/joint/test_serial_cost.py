"""Exercise the timing model with independent clips, held work and fractional periods."""
from fractions import Fraction
import unittest

from app_witness import STAGES
from serial_cost import replay, sequence, summarize


def fixture(times, fps=50, gap=2, restart=()):
    cases = {}
    calls = []
    for i, duration in enumerate(times):
        key = f'pair_{i}_{gap}'
        info = dict(gap=gap, fps=fps, start=i, continued=i > 0 and i not in restart)
        cases[key] = dict(info, clip='turn', seed=123)
        ticks = {name+'_ticks': 19200 if name == 'draw' else 0 for name in STAGES}
        calls.append(dict(info, height=720, cache='pair', arm='candidate', pair=key, repetition=1,
                          call_ms=duration, trip_ms=duration-.125, owner_ms=duration-.25, **ticks))
    return {'720': cases}, calls


class TestSerialCost(unittest.TestCase):
    def test_waits_recover_and_reset(self):
        cases, calls = fixture([23, 18, 19, 27, 20], restart=(4,))
        rows = list(replay(cases, reversed(calls)))
        self.assertEqual([r['waiting_ms'] for r in rows], [0, 3, 1, 0, 0])
        self.assertEqual([r['overage_ms'] for r in rows], [3, 1, 0, 7, 0])
        self.assertEqual(rows[0]['outside_owner_ms'], .25)
        self.assertEqual(rows[0]['owner_unstamped_ms'], 21.75)
        group, = summarize(rows)
        self.assertEqual((group['call_over'], group['serial_over'], group['waited']), (2, 3, 2))
        self.assertEqual((group['waiting_p100_ms'], group['total_p95_ms']), (3, 27))

    def test_repetitions_arms_and_caches_are_independent(self):
        cases, calls = fixture([19, 23])
        all_calls = [dict(r, repetition=i, arm=arm, cache=cache) for r in calls
                     for i in (1, 2) for arm in ('prior', 'candidate') for cache in ('default', 'pair')]
        groups = list(summarize(replay(cases, all_calls)))
        self.assertEqual(len(groups), 4)
        self.assertTrue(all((r['samples'], r['waited'], r['serial_over']) == (4, 0, 2) for r in groups))

    def test_nanosecond_boundary_at_60_hz(self):
        # Three calls use exactly 50 ms. A rounded 16.666667 ms interval
        # would hide the first two overruns.
        cases, calls = fixture([16.666667, 16.666667, 16.666666], fps=60, gap=4)
        rows = list(replay(cases, calls))
        self.assertEqual([r['serial_over'] for r in rows], [1, 1, 0])
        self.assertEqual([r['waited'] for r in rows], [0, 1, 1])
        self.assertEqual(rows[-1]['overage_ms'], 0)
        self.assertEqual(rows[0]['period_ms'], 16.666667)

    def test_reserve_and_sample_order(self):
        cases, calls = fixture([18] * 10 + [21, 19])
        cases['720'] = dict(reversed(cases['720'].items()))
        rows = list(replay(cases, reversed(calls), Fraction(2)))
        self.assertEqual([r['start'] for r in rows], list(range(12)))
        self.assertEqual([r['serial_over'] for r in rows], [0] * 10 + [1, 1])
        self.assertEqual(rows[-1]['waiting_ms'], 3)
        self.assertEqual(rows[-1]['overage_ms'], 4)
        for value in (-1, 20, 21, float('nan'), float('inf')):
            with self.assertRaises(ValueError):
                list(replay(cases, calls, value))

    def test_inconsistent_history_fails(self):
        cases, calls = fixture([18, 19, 20])
        for bad in (calls[1:], [*calls, calls[0]], [dict(calls[0], owner_ms=20), *calls[1:]],
                    [dict(calls[0], continued=True), *calls[1:]]):
            with self.assertRaises(ValueError):
                list(replay(cases, bad))
        sources = cases['720']
        for invalid in ({'bogus': sources['pair_0_2']}, {'pair_1_2': sources['pair_1_2']}, {}):
            with self.assertRaises(ValueError):
                list(sequence(invalid))
        for key, change in [('pair_0_2', dict(continued=True)), ('pair_1_2', dict(clip='other')),
                            ('pair_1_2', dict(start=7)), ('pair_1_2', dict(seed=0)),
                            ('pair_1_2', dict(fps=30)), ('pair_1_2', dict(gap=3)),
                            ('pair_1_2', dict(continued=1))]:
            variants = dict(sources)
            variants[key] = dict(sources[key], **change)
            with self.assertRaises(ValueError):
                list(sequence(variants))

    def test_summary_uses_nearest_rank(self):
        cases, calls = fixture(range(1, 21))
        group, = summarize(replay(cases, calls))
        self.assertEqual((group['call_p50_ms'], group['call_p95_ms'], group['call_p100_ms']), (10, 19, 20))
        self.assertEqual(group['call_over'], 0)


if __name__ == '__main__':
    unittest.main()
