#!/usr/bin/env python3
"""Offline tests for selected stream identity, input direction and response ordering."""
import gzip
import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from render import digest
from witness import inspect, pack


class TestWitness(unittest.TestCase):
    def test_reverse_pair(self):
        with TemporaryDirectory() as name:
            work = Path(name)
            n = 720*1280*4
            endpoints = work / 'real.rgba'
            endpoints.write_bytes(b'A'*n+b'B'*n+b'C'*n)
            metadata = dict(real_sha256=digest(endpoints), coverage=dict(corrections=3))
            arm = dict(input=metadata, worker=dict(driver='neuron'),
                       crc32={'3':['00000010', '00000020', '00000030', '00000040']})
            info = dict(fixture=dict(scene='test', seed=123, fps=40, height=720, frames=3, warm=1),
                        gaps=[3], reverse=True, before=arm, after=arm)
            (work / 'info.json').write_text(json.dumps(info))
            request = (work, work, 3, 1)
            file = work / 'sequence.gz'
            result = pack(file, 720, [request])
            with gzip.open(file, 'rb') as stream:
                self.assertEqual(stream.read(7), b'JFG2'+bytes((1, 3, 40)))
                self.assertEqual(stream.read(n), b'C'*n)
                self.assertEqual(stream.read(), b'B'*n)
            self.assertEqual(result['pair_0_3']['prior'], ['00000040', '00000030'])
            with endpoints.open('r+b') as stream:
                stream.write(b'!')
            with self.assertRaises(ValueError):
                pack(work / 'changed.gz', 720, [request])

    def test_responses(self):
        with TemporaryDirectory() as name:
            log = Path(name) / 'replay.log'
            expected = {'720': {'pair_0_2': {'prior':['00000010'], 'candidate':['00000020']}}}
            records = []
            for arm, crc in expected['720']['pair_0_2'].items():
                records.extend([f'frame {arm} 720 pair_0_2 0 1 {crc[0]}',
                                f'decision {arm} 720 pair_0_2 0',
                                f'time {arm} 720 pair_0_2 0 1 100 90 0 2 0',
                                f'complete {arm} 720 0'])
            expected['720']['pair_0_2'].update(prior_cut=0, candidate_cut=0)
            good = '\n'.join(records)+'\n'
            log.write_text(good)
            inspect(expected, [log])
            for bad in (good+good, good.replace('00000020', '00000010'),
                        good.replace('100 90', '80 90'), good.replace('0 2 0', '0 2 1'),
                        good.replace('decision prior 720 pair_0_2 0', 'decision prior 720 pair_0_2 1')
                            .replace('0 2 0', '0 2 1'),
                        good.replace('complete candidate', 'incomplete candidate')):
                log.write_text(bad)
                with self.assertRaises(ValueError):
                    inspect(expected, [log])


    def test_progressive(self):
        with TemporaryDirectory() as name:
            log = Path(name) / 'replay.log'
            case = dict(prior=['aa', 'bb'], candidate=['aa', 'cc'], prior_cut=0, candidate_cut=0)
            expected = {'720': {'pair_0_3': case}}
            records = []
            for arm in ('prior', 'candidate'):
                for index, crc in enumerate(case[arm], 1):
                    records.extend([f'frame {arm} 720 pair_0_3 0 {index} {crc}',
                                    f'early {arm} 720 pair_0_3 1 {index} {crc}'])
                records.extend([f'decision {arm} 720 pair_0_3 0',
                                f'time {arm} 720 pair_0_3 0 1 100 90 0 6 0',
                                f'stages {arm} 720 pair_0_3 1 1 2 3 4 5 6',
                                f'leading {arm} 720 pair_0_3 1 120 110 70',
                                f'complete {arm} 720 0'])
            good = '\n'.join(records)+'\n'
            log.write_text(good)
            inspect(expected, [log], progressive=True)
            for old, new in [('early prior', 'missing prior'), ('1 2 cc', '1 2 bb'),
                             ('leading candidate', 'missing candidate'), ('120 110 70', '120 110 120'),
                             ('1 2 3 4 5 6', '1 2 3 2 5 6'), ('1 2 3 4 5 6', '1 2 3 4 5 7')]:
                log.write_text(good.replace(old, new))
                with self.assertRaises(ValueError):
                    inspect(expected, [log], progressive=True)


if __name__ == '__main__':
    unittest.main()
