"""Guard the signed control matrix and the separate opt-in GPU route."""
import hashlib
import json
from pathlib import Path
import sys
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import device_score as replay
import worker_score
import sweep_score


def read(name):
    return json.loads((HERE / (name + '.json')).read_bytes())


class Camera(unittest.TestCase):
    def test_production_matches_study(self):
        product = HERE.parents[3] / 'app/gpu'
        receipt = read('modules')
        selected = json.loads((product / 'camera-turn.json').read_text())
        self.assertEqual(selected['modules'], receipt['candidate'])
        for name in ('df_arc.comp', 'df_arc_gate.comp'):
            self.assertEqual(hashlib.sha256((HERE / name).read_bytes()).hexdigest(),
                             selected['files']['shaders/df/'+name])
        fallback = read('fallback')
        self.assertEqual([r['height'] for r in fallback], [720, 1080])
        for row in fallback:
            self.assertCountEqual(row['fallback'], [[step, k] for step in ('shader', 'pipeline')
                                                    for k in selected['modules']])
        policy = read('policy')
        self.assertEqual((policy['pairs'], policy['changed']), (14, 7))
        self.assertEqual(len(policy['differences']), 1)
        self.assertEqual(max(policy['differences'][0][-1].values()), 1)

    def test_nominal_and_shifted(self):
        rows = read('results')
        gate = read('filter')
        for key, field, n in [('all', 'pairs', 472), ('all', 'phases', 930),
                              ('changed', 'pairs', 61), ('changed', 'phases', 125),
                              ('local', 'worse', 12), ('local', 'fixed', 95975648), ('local', 'introduced', 690857)]:
            self.assertEqual(sum(group[key][field] for group in rows.values()), n)
        for group, row in rows.items():
            self.assertEqual(row['losses'], [])
            for field in ('pairs', 'phases'):
                self.assertEqual(sum(v[field] for v in gate['replay'] if v['set'] == group), row['all'][field])
        self.assertEqual(rows['held']['changed']['pairs'], 25)
        self.assertEqual(rows['warm']['changed']['pairs'], 0)
        self.assertEqual(rows['fresh-texture']['changed']['pairs'], 0)
        self.assertEqual(gate['gate']['groups']['accepted']['passed'], 61)
        self.assertLess(gate['gate']['groups']['accepted']['peak'], 14)
        self.assertEqual(gate['gate']['groups']['hard_edit']['passed'], 0)
        timing = read('timing')
        self.assertEqual([len(timing[k]['losses']) for k in ('-4', '4')], [6, 4])
        for delta in ('-4', '4'):
            self.assertEqual(timing[delta]['frames'], 125)
            self.assertTrue(all('rgb' not in loss[-1] for loss in timing[delta]['losses']))
        self.assertEqual(read('recordings')['frames'] + read('chain')['frames'], 1958)

    def test_adverse_same_scene_edits(self):
        edits = read('cuts')
        edits.pop('sha256')
        self.assertEqual(sum(row['pairs'] for row in edits.values()), 156)
        self.assertEqual({k: v['changed'] for k, v in edits.items() if v['changed']},
                         {'jump': 6, 'small_swap': 4})
        for key in ('jump', 'small_swap'):
            self.assertEqual(edits[key]['control']['severe'], 0)
            self.assertGreater(edits[key]['trial']['mae'], 48)
        self.assertEqual(edits['same_recording']['different'], 20)
        self.assertEqual(edits['white']['held'], 1)

    def test_path_and_local_counterexamples(self):
        path, bins = read('trajectory'), read('regions')
        self.assertEqual(path['held']['phases'], 25)
        for kind, losses in [('fixed', 340), ('euler', 12)]:
            totals = bins[kind]
            self.assertEqual((totals['phases'], totals['losses']), (125, []))
            columns = list(totals['zones'].values())
            self.assertEqual(sum(v['tiles_worse'] for v in columns), losses)
            self.assertEqual(sum(v['losses'] + v['severe_losses'] for v in columns), 0)
            self.assertEqual(sum(v['grad_losses'] for v in columns), 1)
            for key, arm in [('old', 'control'), ('new', 'trial')]:
                self.assertEqual(sum(v[key] for v in columns), totals[arm]['rgb'])
            held = path['held'][kind]
            self.assertEqual(held['trial']['rgb'] < held['neuron']['rgb'], kind == 'euler')
        chronology = read('chronological')
        self.assertEqual([chronology[str(i)]['changed']['pairs'] for i in range(3)], [11, 0, 0])
        self.assertEqual(chronology['anchor']['warm_recovered'], 0)

    def test_filtered_replay_identity(self):
        for before, after, key in zip(read('original'), read('device'), replay.CELLS, strict=True):
            self.assertEqual((after['backend'], after['height']), key)
            self.assertEqual(after['images'], before['images'])
            self.assertEqual((after['losses'], after['surprises']), ([], []))
            self.assertEqual(after['changed'], 11 if key[1] == 720 else 6)
            for arm in replay.ARMS:
                self.assertEqual(after['scores'][arm]['rgb'], before['scores'][arm]['rgb'])
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / 'SHA256SUMS').write_text('wrong\n')
            for f in (replay.analyze, worker_score.score, sweep_score.score):
                with self.assertRaisesRegex(ValueError, 'SHA256SUMS'):
                    f(root)

    def test_adapter_coverage(self):
        duplicate, variable = read('worker'), read('sweep-results')
        for driver in ('system', 'turnip'):
            pair = duplicate[driver]
            self.assertEqual(pair['ordinary']['all']['images']['changed'], 0)
            for data in (pair['yaw'], variable[driver]):
                self.assertEqual(data['initial']['images']['changed'], 3)
                self.assertEqual(data['steady']['images']['changed'], 0)
                self.assertEqual(data['all']['images']['losses'], [])
                for arm in replay.ARMS:
                    self.assertEqual(data['all'][arm]['plan'], [0, 0, 0, 48])
                    self.assertEqual(data['all'][arm]['late'][-1], 0)
                    self.assertEqual(data['steady'][arm]['late'][0], 46)
            for arm in replay.ARMS:
                fresh = variable[driver]['adaptive_'+arm]
                self.assertEqual(fresh['schedules'], [[3]*10 + [1]*7 + [3]*7]*2)
                self.assertEqual(fresh['fast']['past_period'], 8 if driver == 'system' else 0)
                for run in fresh['diagnostics']:
                    self.assertEqual(run['cached'], driver == 'system')
                    if driver == 'turnip':
                        self.assertGreater(min(run['direct_ms']), 7*max(run['copied_ms']))


if __name__ == '__main__':
    unittest.main()
