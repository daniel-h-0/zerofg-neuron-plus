"""Validate ordered edge replay, preexisting inputs, paired output and timing receipts."""
import json
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from edge_report import COST, DRIVERS, HERE, PACKET, build, controls, schedule, score
from rim_probe import EDGE


def sample(h):
    refs = controls('system', h)
    for index, repeat, p in schedule(refs, h, 4):
        label, start, factor, (left, right, target, base) = refs[index, p]
        row = dict(driver=DRIVERS['system'][0], height=h, id=index, round=repeat, start=start,
                   factor=factor, phase=p, left=left, right=right, truth=target,
                   ordinary=base, candidate=base, moved=0, fixed=0, added=0, delta=0, adj=0, maximum=0)
        for arm in range(4):
            slot = (arm - index - 1) % 4
            row[f'pos{arm}'] = 3 - slot if repeat % 2 else slot
            row[f'ms{arm}'] = (8, 9, 5, 6)[arm]
        yield row


class TestEdgeReport(unittest.TestCase):
    def test_receipts_and_controls(self):
        self.assertEqual(build.digest(HERE / 'edge.sha256'), PACKET)
        self.assertEqual(build.digest(HERE / 'edge-modules.json'), EDGE)
        modules = json.loads((HERE / 'edge-modules.json').read_text())
        self.assertEqual(tuple(modules), COST)
        self.assertEqual(len({v for entries in modules.values() for v in entries.values()}), 16)
        original = json.loads((HERE / 'modules.json').read_text())
        self.assertEqual(modules['joined'], original['control'])
        self.assertEqual(modules['detail'], original['detail'])
        earlier = json.loads((HERE.parent / 'dispatch/vote-modules.json').read_text())
        self.assertEqual(modules['whole'], earlier['whole'])
        self.assertEqual(build.digest(HERE / 'edge-software.json'),
                         'cb33386a1b307d5f015fca554a8fdb9f3070ab2b4a67776529198f626a86cbd6')
        path = HERE / 'edge-results.json'
        self.assertEqual(build.digest(path), 'e1b2f9c53cacf06eb644410e43e2cbe13b5ef3ce1793c9666b34da8d02e4415f')
        rows = json.loads(path.read_text())
        costs = [r['whole_to_both']['all'] for r in rows]
        self.assertEqual(sum(r['rounds'] * r['quality']['phases'] for r in rows), 1736)
        self.assertEqual(sum(q['pairs'] for q in costs), 468)
        self.assertEqual(sum(q['faster'] for q in costs), 3)
        self.assertTrue(all(q['ordinary_first'] > 0 and q['trial_first'] > 0 for q in costs))
        for entry in rows:
            data = entry['quality']
            if entry['height'] == 720:
                self.assertEqual((data['fixed'], data['added'], data['better'], data['worse']), (575, 113, 67, 17))
            else:
                self.assertEqual((data['fixed'], data['added'], data['better'], data['worse']), (530, 79, 102, 0))

    def test_reject_changes_and_do_not_count_timings_per_phase(self):
        for h in (720, 1080):
            rows = list(sample(h))
            result = score(rows, 'system', h)
            costs = result['whole_to_both']['all']
            self.assertEqual(costs['pairs'], 128 if h == 720 else 106)
            self.assertEqual((costs['paired'], costs['ordinary_first'], costs['trial_first']), (1, 1, 1))
            for k in ('factor', 'phase', 'round', 'id', 'left', 'right', 'truth', 'ordinary',
                      'candidate', 'delta', 'fixed', 'added', 'adj', 'maximum', 'pos1', 'ms0', 'ms2'):
                wrong = [dict(rows[0]), *rows[1:]]
                wrong[0][k] = float('nan') if k.startswith('ms') else wrong[0][k] + 1
                with self.subTest(h=h, field=k), self.assertRaises(ValueError):
                    score(wrong, 'system', h)


if __name__ == '__main__':
    unittest.main()
