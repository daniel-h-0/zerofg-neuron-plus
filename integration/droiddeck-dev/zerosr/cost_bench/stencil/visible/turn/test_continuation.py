"""Guard sustained-turn evidence, including negative edits, optional module selection and late groups."""
import json
from pathlib import Path
import sys
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE / 'continuation'))
import challenge
import prepare
import sweep_score as sweep


def read(name):
    return json.loads((HERE / 'continuation' / (name + '.json')).read_bytes())


class Continuation(unittest.TestCase):
    def test_continued_edge_cases_and_failure_recovery(self):
        edits = read('extra')
        self.assertEqual(edits['tracked']['phases'], 29)
        self.assertFalse(edits['tracked']['losses'])
        self.assertEqual(edits['thin_corner']['losses'][0][:4], [1080, 37, 'thin_corner', 1])
        rows = read('failure')
        self.assertEqual([r['height'] for r in rows], [720, 1080])
        for row in rows:
            self.assertEqual(len(row['cases']), 14)
            for key in ('dispatch', 'camera', 'unsupported'):
                self.assertEqual(row[key][:2], row[key][-2:])
            self.assertEqual(row['camera'][3:5], row['dispatch'][3:5])
            self.assertTrue(all(a != b for a, b in zip(row['camera'][:3], row['dispatch'][:3])))
            for stage in ('shader', 'pipeline'):
                selected = [r for r in row['cases'] if r['stage'] == stage]
                self.assertEqual(len({r['module'] for r in selected}), 7)
                self.assertEqual(sum(r['fallback'] == 'camera' for r in selected), 2)

    def test_older_motion_and_edit_negatives(self):
        previous = read('retained')
        self.assertEqual(sum(p['pairs'] for p in previous.values()), 472)
        self.assertFalse(any(p['changed'] for p in previous.values()))
        edits = read('cuts')
        edits.pop('sha256')
        self.assertEqual(sum(p['pairs'] for p in edits.values()), 156)
        self.assertEqual({k: v['added'] for k, v in edits.items() if v['added']}, {'small_swap': 4})
        self.assertEqual(edits['small_swap']['extension']['severe'], 0)
        self.assertEqual(edits['jump']['extension'], edits['jump']['trial'])
        self.assertGreater(edits['jump']['extension']['severe'], 0)

    def test_continuous_and_interrupted_histories(self):
        for key, counts in [('track', (156, 19, 50)), ('warm', (144, 8, 18))]:
            data = read(key)['all']
            self.assertEqual((data['pairs'], data['changed'], data['phases']), counts)
            self.assertFalse(data['losses'])
            for metric in challenge.METRICS:
                self.assertLess(data['after'][metric], data['before'][metric])
        warm = read('warm')
        self.assertEqual(warm['changed_warmups'], 0)
        self.assertEqual(dict(warm['tracked'], pairs=144), warm['all'])
        self.assertEqual(warm['tracked']['pairs'], 16)
        self.assertGreater(warm['tracked']['local']['worse'], 0)
        self.assertGreater(warm['tracked']['local']['introduced'], 0)
        self.assertEqual(sum(challenge.inside(h, cfg) for h in (720, 1080) for cfg in challenge.further()), 71)
        for h, row in zip((720, 1080), read('retry'), strict=True):
            self.assertEqual((row['height'], row['groups'], row['phases']), (h, 8, 21))
            self.assertEqual(row['modes'], ['control', 'retry', 'abandon'])
            self.assertEqual(len(set(row['initial'])), 3)

    def test_native_controls(self):
        summary = read('station')
        for arm in ('gpu', 'neuron'):
            self.assertEqual(summary['all'][arm]['phases'], 384)
            self.assertEqual(summary['continuous'][arm]['pairs'], 213)
            self.assertEqual(summary['continuous'][arm]['detected'], 0)
            self.assertEqual(summary['still'][arm]['rgb'], 0)
        self.assertEqual(summary['edit']['gpu']['detected'], 0)
        self.assertEqual(summary['edit']['neuron']['detected'], 5)

    def test_device_tradeoffs(self):
        for driver in ('system', 'turnip'):
            result = read('device')[driver]
            guarded = read('fold-device')[driver]
            self.assertEqual(result['all']['images']['changed'], 69)
            self.assertEqual(result['all']['images']['losses'], [])
            self.assertEqual(guarded['all']['images']['changed'], 0)
            self.assertEqual(result['current_sha256'], sweep.PRIOR[driver])
            self.assertEqual(result['arc_sha256'], guarded['current_sha256'])
            self.assertEqual(guarded['arc_sha256'], sweep.REPAIRED[driver])
            self.assertGreater(result['adaptive_arc']['fast']['past_period'],
                               result['adaptive_current']['fast']['past_period'])
            for arm in ('arc', 'current'):
                self.assertEqual(guarded['all'][arm]['groups'], 48)
                self.assertEqual(guarded['all'][arm]['past_period'], 0)
                self.assertGreaterEqual(guarded['all'][arm]['past_first_insert'], 46)
            self.assertLess(guarded['all']['arc']['ready_ms']['p95'],
                            guarded['all']['current']['ready_ms']['p95'])

    def test_signed_replay_and_separated_branches(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            (folder / 'SHA256SUMS').write_text('unexpected')
            for args in ({'follow': True}, {'fold': True}):
                with self.assertRaisesRegex(ValueError, 'SHA256SUMS'):
                    sweep.score(folder, **args)
            with self.assertRaisesRegex(ValueError, 'choose one'):
                sweep.score(folder, fold=True, follow=True)
            for mode, digest in [(False, prepare.NEW), (True, prepare.BORDER)]:
                staged = prepare.stage(folder / ('border' if mode else 'track'), fold=mode)
                self.assertEqual(prepare.digest(staged), digest)
            self.assertEqual(prepare.digest(HERE), prepare.OLD)

    def test_shader_drift_or_missing(self):
        arc, warm = set('abcde'), set('fghij')
        folded = set('fghklmn')
        def table(keys):
            return {k: k for k in keys}
        modules = dict(arc=table(arc), follow=table(warm))
        sweep.verify_shaders(warm, modules, 'arc')
        sweep.verify_shaders(arc, modules, 'current')
        modules.update(fold=table(folded))
        sweep.verify_shaders(warm, modules, 'current')
        sweep.verify_shaders(folded, modules, 'arc')
        for seen in (warm, arc, folded - {'k'}, folded | arc, folded | warm):
            with self.assertRaises(ValueError):
                sweep.verify_shaders(seen, modules, 'arc')


if __name__ == '__main__':
    unittest.main()
