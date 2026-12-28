"""Check the conservative paired-service estimate, including boundary draws."""
from pathlib import Path
import unittest

import spent


class Successor(unittest.TestCase):
    def test_published_intervals_against_game_records(self):
        base = Path(__file__).resolve().parents[2] / 'measurements/evidence'
        data = spent.verify(base)
        self.assertEqual({k: len(v['windows']) for k, v in data.items()}, {'42': 4, '54': 8})
        self.assertEqual(data['54']['windows']['tagrecover']['after_successor'], 238)

    def sample(self, ticket=15, queued=20, src=14, hit=0, start=41, count=1):
        s = {3: dict(time=1, N=[14], W=[10, 15, 40, 50, 51, 60]),
             4: dict(time=11, S=[src, 0, 0, 0, 0, 1], R=[5, hit], N=[ticket],
                     W=[queued], H=[start, 0, 0, 49])}
        record = dict(counts=dict(opportunities=count, corrected=hit, htp_completed=1),
                      sha256={'trace.csv': 'test'})
        return spent.count(s, {}, 10, 20, record)['after_successor']

    def test_only_strictly_earlier_adjacent_successors(self):
        self.assertEqual(self.sample(), 1)
        self.assertEqual(self.sample(queued=40), 0)
        self.assertEqual(self.sample(queued=45), 0)
        self.assertEqual(self.sample(ticket=16), 0)
        self.assertEqual(self.sample(src=15), 0)

    def test_contradictions(self):
        for opts in ({'ticket': 14}, {'hit': 1}, {'start': 38}, {'count': 2}):
            with self.assertRaises(ValueError):
                self.sample(**opts)
