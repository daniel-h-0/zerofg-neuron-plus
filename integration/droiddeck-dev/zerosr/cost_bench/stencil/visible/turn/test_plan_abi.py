"""A mislabeled stage must not stand in for another DroidDeck revision."""
import json
from pathlib import Path
import tarfile
import tempfile
import unittest

import plan_abi as study


class SourceArchive(unittest.TestCase):
    def test_archive_identity_is_independent_of_directory_and_build_name(self):
        a, b = study.BASES
        with tempfile.TemporaryDirectory() as tmp:
            tar = Path(tmp) / (b[:7] + '.tar')
            with tarfile.open(tar, 'w', pax_headers={'comment': a}) as output:
                output.addfile(tarfile.TarInfo('example'))
            pin = study.digest(tar.read_bytes())
            self.assertEqual(study.checked_archive(tar, a, {a: pin}), pin)
            with self.assertRaisesRegex(ValueError, 'revision disagree'):
                study.checked_archive(tar, b, {b: pin})
            with self.assertRaisesRegex(ValueError, 'retained control'):
                study.checked_archive(tar, a, {a: 'f'*64})

    def test_paired_builds_use_the_same_gpu_program(self):
        pairs = json.loads(Path(__file__).with_name('plan-pair.json').read_bytes())
        old = json.loads(Path(__file__).with_name('plan-abi.json').read_bytes())
        self.assertEqual(len(pairs), 2)
        self.assertEqual(len({r['probe'] for r in pairs}), 1)
        for entry, control in zip(pairs, old, strict=True):
            self.assertEqual(entry['revision'], control['revision'])
            self.assertEqual(entry['exports'], control['sha256'])
            self.assertEqual(entry['entries'], control['entries'])
            self.assertEqual(entry['adapter'], control['planner'])
            self.assertEqual(entry['clock'], study.TRIAL['PACED_SHA'])

    def test_guarded_clock_exports(self):
        directory = Path(__file__).parent
        pairs = json.loads((directory / 'continuation/clock-links.json').read_bytes())
        old = json.loads((directory / 'plan-abi.json').read_bytes())
        self.assertEqual(len(pairs), 2)
        for pair, original in zip(pairs, old, strict=True):
            self.assertEqual(pair['revision'], original['revision'])
            self.assertEqual(pair['clock'], study.TRIAL['GUARD_SHA'])
            self.assertEqual(pair['exports'], original['sha256'])
            self.assertEqual(pair['entries'], original['entries'])
            self.assertNotEqual(pair['dispatch'], pair['continued'])

    def test_sources_and_symbol_sets_are_distinct(self):
        rows = json.loads(Path(__file__).with_name('plan-abi.json').read_bytes())
        self.assertEqual({a['revision']: a['archive'] for a in rows}, study.BASES)
        self.assertEqual(len(set(a['sha256'] for a in rows)), 2)
        self.assertEqual(len(set(a['reference'] for a in rows)), 2)


if __name__ == '__main__':
    unittest.main()
