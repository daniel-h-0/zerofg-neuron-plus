"""Camera-edge trial guards. No Vulkan, retained frames or private footage needed."""
import json
from pathlib import Path
import sys
import unittest

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
from rim_probe import ARMS, HERE, build
from rim_replay import SETS, evidence, measure, temporal
from rim_score import intervals, schedule, score


class TestVisible(unittest.TestCase):
    def test_ordinary_outputs_and_schedule(self):
        path = HERE / 'modules.json'
        self.assertEqual(build.digest(path), 'e4653fb9596f5b3ac9e153d595f4395a9425b24107717dcfc836f4d67360daef')
        modules = json.loads(path.read_text())
        self.assertEqual(tuple(modules), ARMS)
        self.assertEqual(len({v for item in modules.values() for v in item.values()}), len(ARMS) * 4)
        control = json.loads((HERE.parent / 'dispatch/vote-modules.json').read_text())
        self.assertEqual(modules['control'], control['joined'])
        self.assertEqual(len(evidence()['recordings']), 20)
        self.assertEqual([len(list(schedule(name))) for name in SETS], [30, 64, 124, 71, 66, 1786, 150])

    def test_quality_receipts_include_local_losses(self):
        path = HERE / 'results.json'
        self.assertEqual(build.digest(path), 'b11b7bf86c63b342adefd10b7543f46640353244748f95b7be66ba5c76f84601')
        data = json.loads(path.read_text())
        self.assertEqual(sum(r['detail']['all']['frames'] for k, r in data.items() if k != 'recordings'), 505)
        self.assertEqual(data['diagnostic']['clip']['all']['neg_delta'], 2332)
        self.assertFalse(any(data[name]['detail']['all']['hud'] for name in data))
        clips = data['recordings']['flat']['clips']
        self.assertEqual((clips['h1_r1']['lost'], clips['h1_r1']['adj']), (95, 282986))
        self.assertEqual((clips['f_level_r1']['delta'], clips['f_level_r1']['adj']), (-5409, 60344))
        trial = data['recordings']['detail']
        stats = trial['all']
        self.assertEqual((stats['improved'], stats['lost'], stats['added'], stats['fixed']),
                         (599, 90, 898, 4798))
        self.assertEqual(trial['losses']['tile_loss_on_win'], 481)
        self.assertEqual(trial['losses']['severe_on_win'], 302)
        self.assertEqual(trial['intervals']['all']['worse'], 56)
        self.assertEqual(trial['clips']['acecloud']['adj'], 135)

    def test_intervals_include_exact_endpoints(self):
        rows = [dict(phase=1, gap=2, delta=7, adj=0), dict(phase=1, gap=4, delta=-2, adj=0),
                dict(phase=2, gap=4, delta=9, adj=-2), dict(phase=3, gap=4, delta=-4, adj=1)]
        self.assertEqual(intervals(rows), dict(pairs=2, better=1, worse=1, residual=7, largest=14))

    def test_changed_pixels_and_temporal_delta(self):
        x = np.zeros((40, 64, 4), dtype='u1')
        x[..., 3] = 255
        truth = x.copy()
        x[0, 0, 0] = 64
        x[0, 1, 0] = 255
        y = truth.copy()
        y[-1, -1, 2] = 64
        y[0, 1, 0] = 63
        m = measure(x, y, truth, False)
        self.assertEqual([m[k] for k in ('moved', 'better', 'worse', 'fixed', 'added')], [3, 2, 1, 2, 1])
        self.assertEqual((m['best'], m['worst'], m['delta']), (-256, 64, -192))
        self.assertEqual(temporal(truth, truth, truth, x, y, truth),
                         dict(adj=-192, adj_better=2, adj_worse=1))
        self.assertEqual(temporal(x, y, truth, x, y, truth), dict(adj=0, adj_better=0, adj_worse=0))
        self.assertEqual(measure(y, y, truth, False)['moved'], 0)

    def test_detect_missing_or_mixed_output(self):
        frame = np.zeros((2, 2, 4), dtype='u1')
        frame[..., 3] = 255
        stats = measure(frame, frame, frame, False)
        stats.update(temporal(*([frame] * 6)))
        name = 'diagnostic'
        rows = []
        for i, gap, phase in schedule(name):
            for arm in ('flat', 'cap'):
                rows.append(dict(dataset=name, clip=f'test_seed{i}_a', start=i, gap=gap, phase=phase,
                                 arm=arm, left='c0'*32, right='c1'*32, truth='c2'*32,
                                 baseline='cc'*32, candidate='cc'*32, **stats))

        def check(r):
            return score(r, name, ('flat', 'cap'))
        self.assertEqual(check(rows)['cap']['all']['changed'], 0)
        with self.assertRaises(ValueError):
            check(rows[1:])
        for key, value in [('left', '00'*32), ('candidate', 'ff'*32), ('adj', 1), ('added', -1), ('phase', 8)]:
            bad = [dict(r) for r in rows]
            bad[1][key] = value
            with self.subTest(key=key), self.assertRaises(ValueError):
                check(bad)


if __name__ == '__main__':
    unittest.main()
