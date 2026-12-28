"""Catch attempts to identify a dispatch by the presence of a pipeline alone."""
import json
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from halo_status import HERE, HISTORICAL, build, split


class HaloDispatch(unittest.TestCase):
    def test_exactly_once_per_phase_when_enabled(self):
        off = tuple((i, 9, 0, 0, 0) for i in range(1, 4))
        halo = tuple((i, 13, 2, 2, 1) for i in range(1, 4))
        on = tuple(x for pair in zip(halo, off) for x in pair)
        self.assertEqual(split(on, 4, True), (off, 3))
        self.assertEqual(split(off, 4, False), (off, 0))
        for schedule, enabled in [(off, True), (on, False), (on[1:], True), ((on[0],) + on, True)]:
            with self.assertRaisesRegex(ValueError, 'unexpected halo'):
                split(schedule, 4, enabled)

    def test_old_and_enabled_evidence(self):
        path = HERE / 'halo-seen.json'
        self.assertEqual(build.digest(path), 'ce4d9bec96f9ca6a7309b6d3bbee7c4ed3230084574397cf81ecf1e421caab67')
        previous = HERE.parent / 'halo-software.json'
        self.assertEqual(build.digest(previous), HISTORICAL)
        rows = json.loads(path.read_text())
        self.assertEqual(sum(r['enabled']['dispatches'] for r in rows), 6568)
        self.assertEqual(sum(r['different_phases'] for r in rows), 375)
        for old, row in zip(json.loads(previous.read_text()), rows, strict=True):
            self.assertEqual(row['normal']['dispatches'], 0)
            self.assertEqual(row['normal']['output_sha256'], old['digest_without_timings'])
            self.assertEqual(row['enabled']['dispatches'], 4 * old['phases'] * old['rounds'])
            self.assertNotEqual(row['normal']['schedule_sha256'], row['enabled']['schedule_sha256'])


if __name__ == '__main__':
    unittest.main()
