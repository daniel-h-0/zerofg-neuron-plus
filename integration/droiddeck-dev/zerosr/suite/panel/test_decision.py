"""Test both decision bounds, including job and ticket discontinuities."""
import json
from pathlib import Path
import unittest

import decision


class TestDecision(unittest.TestCase):
    def test_public_windows(self):
        evidence = Path(__file__).resolve().parents[2] / 'measurements/evidence'
        receipts = sorted(evidence.glob('game-bound-*.json'))
        self.assertGreaterEqual(len(receipts), 2)
        for path in receipts:
            receipt = path.with_name(path.name.replace('-bound-', '-pair-'))
            result = json.loads(path.read_text())
            self.assertEqual(decision.digest(receipt), result['receipt'])
            windows = {w['name']: w for w in json.loads(receipt.read_text())['windows']
                       if decision.paired(w)}
            self.assertEqual(windows.keys(), result['windows'].keys())
            for name, sample in result['windows'].items():
                row, counts = windows[name], sample['counts']
                self.assertEqual(row['sha256']['trace.csv'], sample['trace'])
                self.assertEqual(row['counts']['opportunities'], sample['opportunities'])
                self.assertEqual(row['counts'].get('corrected', 0),
                                 counts.get('hit', 0) + counts.get('outside_hit', 0))
                self.assertEqual(sum(counts.values()), sample['opportunities'])
                self.assertTrue(all(isinstance(n, int) and n > 0 for n in counts.values()))
                joined = sample['opportunities'] - counts.get('outside_hit', 0) - counts.get('outside_miss', 0)
                self.assertEqual(sample['ms'].get('selection_bound', {}).get('n', 0), joined)

    def sample(self, *, h=(41, 43, 45, 47, 49), w=(20, 25, 40, 50, 52, 61), hit=0,
               prev=14, ticket=16, incoming=16, flags=1, cfg=None, after=55, expected=1):
        def make(t, sample, when, **data):
            return dict(time=when, S=[t, 0, 0, sample, 0, 1], R=[5, hit], **data)
        draw = make(15, 10, after, W=[56], N=[ticket])
        if h:
            draw['H'] = [*h, 1]
        successor = make(incoming, 46, 90)
        successor['S'][-1] = flags
        data = {3: make(prev, 1, 12, W=w, N=[15]), 4: draw, 5: successor}
        req = dict(generation='neuron', grid='npu', continuous=True, schedule='early')
        req.update(cfg or {})
        row = dict(requested=req, sha256={'trace.csv': 'abc'},
                   counts=dict(opportunities=expected, corrected=hit, htp_completed=int(bool(h))))
        return decision.count(data, 40, 60, row)['counts']

    def test_decision(self):
        self.assertEqual(self.sample(hit=1), {'hit': 1})
        self.assertEqual(self.sample(), {'overlap': 1})
        self.assertEqual(self.sample(h=(41, 42, 43, 44, 45)), {'early_reply': 1})
        self.assertEqual(self.sample(h=None), {'no_reply': 1})
        self.assertEqual(self.sample(h=(41, 42, 43, 44, 55)), {'overlap': 1})
        self.assertEqual(self.sample(h=(41, 42, 43, 44, 56)), {'publish': 1})

    def test_progress(self):
        for name, w in [('queue', (20, 56, 60, 61, 62, 63)), ('fence', (20, 55, 60, 61, 62, 63))]:
            self.assertEqual(self.sample(h=None, w=w), {name: 1})
        for i, name in enumerate(('dispatch', 'prepare', 'lease', 'execute', 'publish')):
            h = tuple(range(56-i, 61-i))
            self.assertEqual(self.sample(h=h, w=(20, 25, 40, 60, 62, 65)), {name: 1})

    def test_gaps_and_reused_first_source(self):
        for opts in ({'prev': 15}, {'ticket': 17}, {'incoming': 17}, {'flags': 0}):
            self.assertEqual(self.sample(**opts), {'outside_miss': 1})
            self.assertEqual(self.sample(**opts, hit=1), {'outside_hit': 1})

    def test_wrong_route_clock_or_population(self):
        for opts in ({'cfg': {'schedule': 'current'}}, {'cfg': {'generation': 'gpu'}},
                     {'after': 45}, {'after': 57}, {'expected': 2}, {'hit': 1, 'h': None},
                     {'hit': 1, 'h': (41, 42, 43, 44, 56)}, {'h': (39, 42, 43, 44, 45)}):
            with self.assertRaises(ValueError):
                self.sample(**opts)
