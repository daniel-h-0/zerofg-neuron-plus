"""A corrected source and a delivered uncorrected one cannot substitute for each other."""
import unittest
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest.mock import patch

import series
from test_panel import events


def real(label, signal, *, flags=17, hit=1, status='unique_signal'):
    return dict(flags=flags, corrected=hit, producer=label, frame=label // 10,
                slots=[dict(phase='generated_1', status='unique_signal', signal=signal-1),
                       dict(phase='real', status=status, signal=signal)])


def result(*frames, matched):
    return dict(frames=frames, counts={'opportunities': sum(f['flags'] & 1 for f in frames)},
                phases={'real': {'layer_exact': matched}})


class Intersection(unittest.TestCase):
    def test_projection_runs_use_source_ids_phase_and_draw_lock(self):
        def draw(n, *, locked=True, motion=False, phase=None, stamp=None):
            f = real(10*n, 1000, flags=1 | (16 if locked else 2) | (192 if motion else 0))
            f.update(phase=n % 4 if phase is None else phase,
                     producer=10*n if stamp is None else stamp)
            return f

        frames = [draw(1), draw(2), real(20, 210, flags=16), draw(3),
                  draw(4, motion=True), draw(5, locked=False), draw(6),
                  draw(8), draw(9, phase=2), draw(10, stamp=88), draw(11, stamp=0),
                  draw(12), draw(12)]
        counts = series.source_runs(frames)
        self.assertEqual(counts['new'], 12)
        self.assertEqual(counts['longest'], 6)
        self.assertEqual(counts['last_four'], 3)
        self.assertEqual(counts['four_locked'], 1)
        self.assertEqual(counts['motion_with_four_locked'], 1)
        self.assertEqual(counts['unlabelled'], 1)
        self.assertEqual(counts['phase_change'], 1)
        self.assertEqual(counts['nonincreasing'], 2)
        self.assertEqual(counts['skip_one'], 1)
        self.assertEqual(counts['start'], 2)

    def test_window_without_prior_labels(self):
        frames = [dict(real(i*10, 300, flags=209), phase=i % 4) for i in (2, 7, 8, 9)]
        counts = series.source_runs(frames)
        self.assertEqual(counts['motion'], 4)
        self.assertEqual(counts['last_four'], 0)
        self.assertEqual(counts['skip'], 1)
        self.assertEqual(counts['skip_one'], 0)
        self.assertEqual(counts['longest'], 3)

    def test_repeated_phase_unmatched_signals_and_delayed_decision(self):
        data = result(real(0, 100), real(10, 110, hit=0, flags=241), real(20, 120),
                      real(30, 140, flags=241, hit=None), real(40, 150, flags=240),
                      real(50, 160, flags=241), real(60, 170, status='shared_signal'),
                      matched=5)
        totals = series.intersection(data, {100, 110, 119, 140, 150, 160, 170})
        self.assertEqual(totals['opportunities'], 6)
        self.assertEqual(totals['exact'], 4)
        self.assertEqual(totals['corrected'], 2)
        self.assertEqual(totals['motion'], 3)
        self.assertEqual(totals['both'], 1)
        self.assertEqual(totals['unique_labels'], 3)
        self.assertEqual(totals['linked_locked'], 3)
        self.assertEqual(totals['first_label_to_signal_ms']['n'], 3)
        self.assertEqual(totals['linked_both'], 1)
        self.assertEqual(totals['guarded_locked'], 0)
        self.assertEqual(totals['worst_without_correction'], 3)

    def test_missing_label_reuse_and_invalid_age(self):
        data = result(real(10, 200, flags=25), real(10, 210), real(0, 220), matched=3)
        counts = series.intersection(data, [200, 210, 220])
        self.assertEqual(counts['duplicated_labels'], 1)
        self.assertEqual(counts['unique_labels'], 1)
        self.assertEqual(counts['linked_corrected'], 1)
        self.assertEqual(counts['guarded_locked'], 1)
        with self.assertRaisesRegex(ValueError, 'layer does not match'):
            series.intersection(data, [200])
        with self.assertRaisesRegex(ValueError, 'negative frame age'):
            series.intersection(result(real(100, 90), matched=1), [90])
        broken = real(100, 110)
        broken['slots'].append(broken['slots'][-1])
        with self.assertRaisesRegex(ValueError, 'ambiguous real'):
            series.intersection(result(broken, matched=1), [110])

    def test_duplicate_traversal_and_overlap(self):
        with patch.object(series, 'sample', return_value=dict(
                start=10, end=20, joint=dict(corrected=1, opportunities=1), unique_per_second=100)):
            for labels in (['/unrelated'], ['../bad'], ['a', 'a'], ['a', 'b']):
                with self.subTest(labels=labels), self.assertRaises(ValueError):
                    series.reduce_series(Path('.'), labels)

    def test_window_hashes_and_mixed_routes(self):
        with TemporaryDirectory() as tmp:
            window = Path(tmp)
            (window / 'start').write_text('45')
            (window / 'end').write_text('110')
            (window / 'ring').write_text(
                'NAME droiddeck_wayland_game#12\nMARK 1\n18\n0 36 0\n0 72 0\n'
                'MARK 2\n18\n0 72 0\n0 90 0\n0 126 0\nEND\n')
            trace = window / 'trace.csv'
            trace.write_text(events())
            result = series.sample(window)
            self.assertEqual(result['joint']['exact'], 1)
            self.assertNotIn('frames', result)
            self.assertEqual(result['sha256'], series.sample(window)['sha256'])
            self.assertEqual(set(result['sha256']), {'start', 'end', 'ring', 'frames', 'trace.csv'})
            trace.write_text(events().replace(',54,3,3,2,1280,', ',54,3,4,2,1280,'))
            with self.assertRaisesRegex(ValueError, 'changed route'):
                series.sample(window)


if __name__ == '__main__':
    unittest.main()
