"""Regression checks for setup omission and both new and preexisting pipeline caches."""
import csv
import json
from pathlib import Path
import shutil
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from quiet_report import DRIVERS, HERE, analyze, digest, pins, sequence


def fake(root):
    hashes = pins()
    shutil.copyfile(HERE / 'quiet.sha256', root / 'SHA256SUMS')
    reference = json.loads((HERE.parent / 'policy-results.json').read_text())
    pid = 0
    for r in reference:
        h, driver = r['height'], r['driver']
        turnip = int(driver == 'turnip')
        second = (h == 720) == bool(turnip)
        dev, version = DRIVERS[driver]
        for i, mode in enumerate((1, 0, 1, 2, 1, 2, 0, 2, 0, 1, 2), -1):
            for slot, arm in enumerate(sequence(i, driver)):
                pid += 1
                path = root / f'{arm}-{driver}-{h}-{i}'
                orig = 100 if arm == 'base' or i == 9 else 90
                size = 100 if arm == 'base' else 90
                peer = (size if i == 9 and second else orig) if mode != 1 or second else 0
                prior = 0 if mode == 1 else orig
                meta = dict(app=hashes[f'{arm}-{h}'], driver=driver, slot=slot, result=0)
                path.with_suffix('.json').write_text(json.dumps(meta))
                path.with_suffix('.err').write_text(
                    f'driver={dev} version={version}\nsaved={size} ns=10 prior={prior} digest={size} '
                    f'peer={peer} peer_digest={peer} turnip={turnip}\n')
                with path.with_suffix('.csv').open('w') as stream:
                    for j, crc in enumerate(r['fingerprints']):
                        count = (2, 1, 0)[min(2, j)]
                        row = dict(pid=pid, driver=dev, version=version, height=h, mode=mode, frame=j,
                                   factor=(2, 4, 2, 3, 4, 2, 3, 4)[j], before=prior, loaded=int(mode == 2),
                                   setup_ns=size * 100000, setup_n=14 if arm == 'base' else 12, record_ns=1000,
                                   compile_n=count, cached=count if mode else 0, gpu_ms=size / 100, crc=crc)
                        if not j:
                            writer = csv.DictWriter(stream, row)
                            writer.writeheader()
                        writer.writerow(row)


class Quiet(unittest.TestCase):
    def test_probe_and_software(self):
        self.assertEqual(len(pins()), 6)
        control = HERE / 'quiet-software.json'
        self.assertEqual(digest(control), 'c59b86cea8511a52887601387814b1039a893ed5a3d501854c4fc9ba96e0d21b')
        result = json.loads(control.read_text())
        self.assertEqual(len(result['restarts']), 4)
        self.assertTrue(all(r['migration']['before'] > 0 for r in result['restarts']))
        guards = result['guards']
        self.assertEqual(len([r for r in guards if r.get('rejected')]), 4)
        for row in guards:
            if row['mode'] != 'reject':
                self.assertEqual(row['pipelines'], 12 + row['halo'] + int(row['mode'] == 'packed'))

    def test_per_process_deltas_and_cache_migration(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            fake(root)
            result = analyze(root)
            self.assertEqual(len(result), 4)
            for row in result:
                self.assertEqual(row['migration'], dict(before=100, saved=90))
                self.assertEqual(row['paired']['combined_ms']['restored']['trials'], [-1] * 3)
                self.assertEqual(row['paired']['warm']['3']['gpu_ms']['faster'], 9)
            path = root / 'lean-system-720-9.csv'
            with path.open() as stream:
                rows = list(csv.DictReader(stream))
            for k, v in [('setup_n', '14'), ('before', '90'), ('loaded', '0'), ('compile_n', '0'),
                         ('crc', '0'), ('pid', '-1'), ('gpu_ms', 'nan')]:
                with path.open('w') as stream:
                    writer = csv.DictWriter(stream, rows[0])
                    writer.writeheader()
                    writer.writerow({**rows[0], k: v})
                    writer.writerows(rows[1:])
                with self.subTest(k=k), self.assertRaises(ValueError):
                    analyze(root)

    def test_preserve_historical_setup_count_and_trial_order(self):
        self.assertEqual(sequence(1, 'system'), ('lean', 'base'))
        self.assertEqual(sequence(1, 'turnip'), ('base', 'lean'))
        self.assertEqual(sequence(9, 'system'), ('lean',))
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            fake(root)
            for name, key, value in [('base-system-720-0.json', 'slot', 1),
                                     ('lean-system-720-9.json', 'app', 'different')]:
                path = root / name
                original = path.read_text()
                path.write_text(json.dumps({**json.loads(original), key: value}))
                with self.assertRaises(ValueError):
                    analyze(root)
                path.write_text(original)
            path = root / 'base-system-720-0.csv'
            path.write_text(path.read_text().replace(',14,', ',12,'))
            with self.assertRaisesRegex(ValueError, 'setup'):
                analyze(root)

    def test_recorded_driver_pair(self):
        path = HERE / 'quiet-device.json'
        self.assertEqual(digest(path), 'c5a2597102ec50a1befcbabfba7b7b2f2359fa4500169c3c3ae5bc5edd2f006c')
        rows = json.loads(path.read_text())
        self.assertEqual({(r['driver'], r['height']) for r in rows},
                         {(d, h) for d in ('system', 'turnip') for h in (720, 1080)})
        self.assertEqual(sum(len(r['signatures']) for r in rows), 84)
        values = [dt for r in rows for group in r['paired']['combined_ms'].values() for dt in group['trials']]
        self.assertEqual(len(values), 36)
        self.assertLess(max(values), 0)
        for r in rows:
            self.assertEqual(r['base']['fingerprints'], r['lean']['fingerprints'])
            self.assertEqual(r['migration']['before'], r['migration']['saved'])
            self.assertLess(max(r['lean_files']), min(r['base_files']))
            for group in r['paired']['warm'].values():
                for value in group.values():
                    self.assertEqual(value['launches'], 9)


if __name__ == '__main__':
    unittest.main()
