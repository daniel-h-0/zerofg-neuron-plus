"""Cover the two driver orders, saved-cache chain and exact payload checks."""
import hashlib
import json
from pathlib import Path
import shutil
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import pool_report as report
from quiet_report import DRIVERS


def fixture(root):
    hashes = report.pins()
    shutil.copyfile(report.HERE / 'pool.sha256', root / 'SHA256SUMS')
    controls = json.loads((report.HERE.parent / 'quiet-device.json').read_text())
    frames = {(r['driver'], r['height']): r['fingerprints'] for r in controls}
    pid = 0
    for h in (720, 1080):
        files = {}
        for i in range(-1, 4):
            for d in (('system', 'turnip') if h == 720 else ('turnip', 'system')):
                mode = 1 if i < 0 else 2
                for slot, arm in enumerate(report.sequence(i, d)):
                    pid += 1
                    path = root / f'{arm}-{d}-{h}-{i}'
                    meta = dict(result=0, app=hashes[f'{arm}-{h}'], driver=d, slot=slot)
                    path.with_suffix('.json').write_text(json.dumps(meta))
                    ident, version = DRIVERS[d]
                    other = 'turnip' if d == 'system' else 'system'
                    peer = files.get(other, 0)
                    prior = files.get(d, 0)
                    files[d] = pid
                    log = (f'driver={ident} probe\nsaved=256 ns=10 prior={prior} digest={pid} '
                           f'peer={256 if peer else 0} peer_digest={peer} turnip={int(d == "turnip")}\n')
                    path.with_suffix('.err').write_text(log)
                    lines = ['pid,driver,version,height,mode,frame,factor,before,loaded,setup_ns,setup_n,'
                             'record_ns,compile_n,cached,gpu_ms,crc']
                    for n, crc in enumerate(frames[d, h]):
                        factor = (2, 4, 2, 3, 4, 2, 3, 4)[n]
                        built = (2, 1, 0)[min(n, 2)]
                        cost = 100 if arm == 'base' else 90
                        lines.append(f'{pid},{ident},{version},{h},{mode},{n},{factor},{256 if prior else 0},'
                                     f'{mode-1},{cost},12,{cost},{built},{built},1.0,{crc}')
                    path.with_suffix('.csv').write_text('\n'.join(lines) + '\n')


class Pool(unittest.TestCase):
    def test_swapped_orders_and_controls(self):
        for driver, expected in [('system', 'ABBA'), ('turnip', 'BAAB')]:
            self.assertEqual(report.sequence(-1, driver), ('base',))
            order = ['A' if report.sequence(i, driver)[0] == 'base' else 'B' for i in range(4)]
            self.assertEqual(''.join(order), expected)
        rows = json.loads((report.HERE / 'quiet-traces.json').read_text())
        self.assertEqual(sum(r['writes'] for r in rows), 66172)
        self.assertEqual(sum(r['calls'] for r in rows), 2832)
        self.assertEqual(sum(r['case'] == 'invalid' for r in rows), 4)

    def test_measured_regression_survives_the_screen(self):
        path = report.HERE / 'pool-device.json'
        self.assertEqual(hashlib.sha256(path.read_bytes()).hexdigest(),
                         '1f6f8e4940f72431237ef18a0bd2931be1b7fbbc8cac5ae510f5a5f04e349e2b')
        rows = json.loads(path.read_text())
        self.assertFalse(report.qualifying(rows))
        self.assertEqual(sum(len(r['files']) for r in rows), 36)
        self.assertEqual(sum(r['paired']['combined_ms']['faster'] for r in rows), 7)
        regression, = [r for r in rows if r['driver'] == 'turnip' and r['height'] == 1080]
        self.assertEqual(regression['paired']['combined_ms']['faster'], 0)
        self.assertTrue(all(v > 0 for v in regression['paired']['combined_ms']['trials']))

    def test_reject_coverage_or_cache_breaks(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            fixture(root)
            result = report.analyze(root)
            self.assertTrue(report.qualifying(result))
            with self.assertRaises(ValueError):
                report.qualifying(result[1:])
            for group, field in (('setup_ms', 'paired'), ('setup_ms', 'lean_first'),
                                 ('combined_ms', 'base_first'), ('all_record_ns', 'paired')):
                check = result[-1]['paired'][group]
                old = check[field]
                check[field] = 1
                self.assertFalse(report.qualifying(result))
                check[field] = old
            for row in result:
                self.assertEqual(row['paired']['all_record_ns']['trials'], [-10] * 4)
                self.assertEqual(row['paired']['setup_ms']['base_first'], -.00001)
            for ext, before, after in (('.err', 'peer_digest=', 'peer_digest=98'),
                                       ('.json', '"slot": 0', '"slot": 1'),
                                       ('.csv', ',12,100,', ',14,100,'),
                                       ('.csv', ',1.0,', ',1.0,9')):
                path = root / ('base-system-720-0' + ext)
                original = path.read_text()
                self.assertIn(before, original)
                path.write_text(original.replace(before, after, 1))
                with self.assertRaises(ValueError):
                    report.analyze(root)
                path.write_text(original)


if __name__ == '__main__':
    unittest.main()
