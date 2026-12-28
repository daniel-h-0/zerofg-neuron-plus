"""Check matching shader and schedule receipts, marker coverage and timing units."""
import json
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import scope_probe as probe
from scope_report import ARMS, HERE, breakdown, halo_report, parse, read_votes


def fixture():
    rows, logs = [], []
    for n in (2, 3, 4):
        for r in range(4):
            for slot in range(4):
                arm = halo_report.order(n, r, slot, ARMS)
                ticks = {'whole': 100, 'duo': 94, 'trace': 107, 'clock': 104}[arm]
                rows.append(dict(id=str(n), factor=str(n), round=str(r), phase='1', arm=arm,
                                 slot=str(slot), ms=str(ticks * .01)))
                if arm in ARMS[2:]:
                    cam = 12 if arm == 'trace' else 6
                    flow = [f'1:12:625:1:1:{cam}', '1:11:5:3:1:2', '1:11:1:1:1:1']
                    phases = [m for i in range(1, n) for m in (f'{i}:8:10:6:1:10', f'{i}:9:0:0:0:9')]
                    tail = ticks - cam - 3 - 19 * (n - 1)
                    logs.append(' '.join([f'span {n} {r} {arm} 0.01 {ticks}', *flow, *phases, str(tail)]))
    return logs, rows


class Scope(unittest.TestCase):
    def test_source_and_inputs(self):
        self.assertEqual(len(probe.verify()), 4)
        files = (HERE / 'scope.sha256').read_text().splitlines()
        old = (HERE.parent / 'whole.sha256').read_text().splitlines()
        self.assertEqual([r for r in files if '  fg-' not in r], [r for r in old if '  fg-' not in r])

    def test_independent_host_reports(self):
        path = HERE / 'scope-software.json'
        self.assertEqual(probe.build.digest(path), '73465699834ee68c9f8f6e645810abaf2c403e7f89491b42504acb703a06a8c9')
        results = json.loads(path.read_text())
        captures = [r for r in results if 'votes' in r]
        marked = [r for r in results if 'profile' in r]
        self.assertEqual(sum(r['votes']['winners'] for r in captures), 205)
        self.assertEqual(sum(r['votes']['votes'] for r in captures), 47500)
        self.assertEqual(sum(r['profile']['spans'] for r in marked), 410)
        for rows in (captures, marked):
            self.assertEqual(sum(r['phases'] for r in rows), 349)

    def test_measure_overhead_against_own_control(self):
        logs, rows = fixture()
        record = breakdown(logs, rows, False)
        self.assertEqual(record['spans'], 24)
        self.assertEqual(record['whole_overhead']['paired'], .07)
        self.assertEqual(record['duo_overhead']['paired'], .1)
        self.assertEqual(record['duo_overhead']['retry'], .1)
        self.assertEqual(record['2']['camera']['paired'], -.06)
        self.assertEqual(record['all']['ms']['paired'], -.03)
        self.assertEqual(record['4']['final']['before'], .3)
        self.assertEqual(record['3']['clean']['after'], .18)
        self.assertFalse('whole_overhead' in breakdown(logs, rows, True))

    def test_reject_incomplete_or_inconsistent_timestamps(self):
        logs, rows = fixture()
        marked = next(r for r in rows if r['arm'] in ARMS[2:])
        for replacement in ('0.0', 'inf', 'nan'):
            with self.subTest(replacement=replacement), self.assertRaises(ValueError):
                parse(logs[0].replace('0.01', replacement), marked)
        for a, b in (('625', '624'), ('1:11:1', '1:10:1'), ('1:8:', '2:8:'), ('1:9:0', '1:9:1'),
                     ('1:8:10:6', '1:8:10:7'), ('1:9:0:0:0:9', '1:9:0:0:0:8')):
            self.assertIn(a, logs[0])
            broken = [logs[0].replace(a, b), *logs[1:]]
            with self.subTest(a=a), self.assertRaises(ValueError):
                breakdown(broken, rows, True)
        for broken in (logs[:-1], logs[::-1], [logs[0], *logs]):
            with self.assertRaises(ValueError):
                breakdown(broken, rows, True)

    def test_real_and_discontinuous_fresh_counts(self):
        lines = [f'camera {i} 0 {int(f)} 0 {162 * f} 42'
                 for i in range(160) for f in (i % 8 in (0, 4, 6),)]
        self.assertEqual(read_votes(lines, 720)['votes'], 37500)
        with self.assertRaises(ValueError):
            read_votes([*lines[:-1], 'camera 159 0 1 0 162 42'], 720)
        ids = {0, 6, 9, 11, 17, 20, 22, 28, 31, 33, *range(39, 45)}
        lines = [f'camera {i} 0 {int(i in ids)} 0 {328 * (i in ids)} 42' for i in range(45)]
        self.assertEqual(read_votes(lines, 1080)['votes'], 10000)

    def test_recorded_driver_pair(self):
        path = HERE / 'scope-device.json'
        self.assertEqual(probe.build.digest(path), '30047664f70494fa1b1ea3f34cad7c12ead3186d3f1f6d2bf95e02afb740b2ce')
        rows = json.loads(path.read_text())
        self.assertEqual([(r['driver'], r['height']) for r in rows],
                         [(d, h) for d in ('system', 'turnip') for h in (720, 1080)])
        self.assertEqual(sum(r['profile']['spans'] for r in rows), 3280)
        self.assertEqual(sum(r['phases'] for r in rows), 698)
        for row in rows:
            table = row['duo']
            self.assertEqual(table['all']['pairs'], 2 * row['pairs'])
            self.assertLess(table['all']['four_round_paired'], 0)
            for key in ('first', 'paired', 'retry', 'ordinary_first', 'trial_first'):
                self.assertLess(table['all'][key], 0)
            for key in ('2', '3', '4'):
                self.assertLess(table[key]['paired'], 0)
            data = row['profile']
            self.assertLess(data['all']['camera']['paired'], 0)
            for label in ('whole_overhead', 'duo_overhead'):
                self.assertEqual(data[label]['pairs'], table['all']['pairs'])


if __name__ == '__main__':
    unittest.main()
