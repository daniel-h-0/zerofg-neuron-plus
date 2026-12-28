"""Exercise placement, timing and image provenance checks without a device or capture files."""
import csv
import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from score import ICD, read, schedule, timing  # noqa: E402
from study import HERE, build, inputs  # noqa: E402


def rows(height):
    source = json.loads((HERE / f'clip-{height}.json').read_text())
    plan = list(schedule(source['scenes']))
    for i in range(4):
        for entry in plan:
            active = (entry['id'] == 7 and entry['phase'] == 2)
            yield dict(entry, driver=ICD['host'], height=height, round=i, first=(i + entry['id']) % 2,
                       discarded=int(i == 3), ms0=1, ms1=2 if i in (1, 2) else 15, alpha=0, outside=0,
                       fixed=int(active), added=0, severe0=int(active), severe1=0, changed=int(active),
                       bars=int(active), hud=0, other=0, crc0=99, crc1=99 + int(active))


def check(samples, height):
    with tempfile.TemporaryDirectory() as temp:
        path = Path(temp) / 'host.csv'
        with path.open('w') as f:
            writer = csv.DictWriter(f, fieldnames=list(samples[0]))
            writer.writeheader()
            writer.writerows(samples)
        return read(path, 'host', height)


class Ink(unittest.TestCase):
    def test_measurements(self):
        inputs()
        for name, sha in (
            ('controls', '88b0165bb172a4b9ed9f22f8c4104a3890c52437a1e92f76104b14a8a55fca8f'),
            ('software', '8265ac8463b69fd18a4eb4b6b246c21aed8c6e5af6eef58f7d3aef5af78ffdca'),
            ('device', 'a9bb5567c936a1e990c087a69f5a098ee8d492d828f821f4206ebc70c614eafe'),
        ):
            self.assertEqual(build.digest(HERE / f'{name}.json'), sha)
        reports = json.loads((HERE / 'device.json').read_text())
        self.assertEqual(sum(r['rows'] for r in reports), 1560)
        for report in reports:
            self.assertGreater(report['all']['hud_added'], 0)
            self.assertEqual(report['factor']['3']['changed'], 0)
        study = json.loads((HERE / 'controls.json').read_text())
        self.assertEqual(len(study['hud']['trials']), 18)
        for result in study['hud']['trials'].values():
            net = result['net_severe_fixed']
            self.assertTrue(net['pre'] < 0 or net['reg'] < 0)
        for arm in ('edge2', 'joined'):
            report = study[arm + '_negative_controls']
            self.assertEqual(report['signal']['rows'], 896)
            self.assertEqual(report['recordings']['phases'], 1786)
        for arm in ('ink', 'conservative'):
            trials = study[arm]['pre-720']['events']
            self.assertLess(trials['uniform']['rgb_delta'], 0)
            self.assertGreater(trials['early']['rgb_delta'], 0)
            self.assertGreater(trials['wait']['rgb_delta'], 0)

    def test_each_pair_is_timed_once(self):
        for height, pairs in ((720, 78), (1080, 45)):
            result = timing(check(list(rows(height)), height))
            self.assertEqual(result['all']['batches'], 2 * pairs)
            self.assertEqual(result['active']['batches'], 2)
            self.assertEqual(result['active']['by_order'], [1, 1])

    def test_rejects_wrong_sources_and_missing_rounds(self):
        samples = list(rows(720))
        with self.assertRaises(ValueError):
            check(samples[:-1], 720)
        for key in ('crcGT', 'crcA', 'tick', 'first', 'discarded', 'outside', 'alpha', 'broken', 'ms0'):
            broken = [dict(r) for r in samples]
            broken[-1][key] = 0 if key == 'ms0' else broken[-1][key] + 1
            with self.subTest(key=key), self.assertRaises(ValueError):
                check(broken, 720)


if __name__ == '__main__':
    unittest.main()
