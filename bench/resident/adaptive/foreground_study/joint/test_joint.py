#!/usr/bin/env python3
"""Small offline tests for clock alignment, manifest and per-target scoring."""
import csv
import json
from pathlib import Path
import tempfile
import unittest

from reconstruct import check_order, coverage, fixture
from render import digest, ticks
from score import backwards, check_hud, compare, schedule


class TestJoint(unittest.TestCase):
    def test_clock(self):
        info = dict(frames=24, warm=14, rate=12, ticks=ticks(24, 14, 12))
        self.assertEqual(len(info['ticks']), 69)
        self.assertEqual(info['ticks'][14:21], [168, 171, 172, 174, 176, 177, 180])
        for gap in (2, 3, 4):
            rows = list(schedule(info, gap))
            self.assertEqual(len(rows), 10+(gap-1)*9)
            self.assertEqual(rows[-1][:2], (23, 0))
            for t, p, k, left, right in rows:
                self.assertEqual(info['ticks'][k], t*12+p*12//gap)
                self.assertEqual(info['ticks'][left], t*12)
                self.assertEqual(info['ticks'][right], (t+bool(p))*12)
        with self.assertRaises(ValueError):
            list(schedule(dict(info, rate=4), 3))

    def test_rotation(self):
        labels = '\n'.join(f'{i} {i%4} 0 0' for i in range(14))
        trace = '\n'.join(f'{i} {i%4} 0 0 0 1 3 99' for i in range(14))
        check_order(labels, trace, True)
        for broken in (trace[:-6], trace[:-4]+'2 99', trace.replace('0 0', '3 1')):
            with self.assertRaises(ValueError):
                check_order(labels, broken, True)

    def test_coverage(self):
        trace = '\n'.join(f'{i} {i%4} 0 {max(0, i-6)}' for i in range(24))
        key = 'Grid dispatches or matched responses: 24'
        self.assertEqual(coverage(trace, key, 24, True), dict(locks=17, corrections=24, frames=24))
        for errors in ('', key+'0', key+'\n'+key):
            with self.assertRaises(ValueError):
                coverage(trace, errors, 24, True)
        with self.assertRaises(ValueError):
            coverage(trace[:-2]+'16', key, 24, True)
        with self.assertRaises(ValueError):
            coverage(trace, key, 24, False)

    def test_reversal(self):
        with tempfile.TemporaryDirectory() as folder:
            a, b = Path(folder) / 'a', Path(folder) / 'b'
            a.write_bytes(b'012345678')
            backwards(a, b, 3, 3)
            self.assertEqual(b.read_bytes(), b'678345012')

    def test_reverse_targets(self):
        # Three real frames with uniformly spaced subframes. Swapping only
        # the phases or only the pair indices fails this replay.
        with tempfile.TemporaryDirectory() as name:
            work = Path(name)
            src = work / 'inputs'
            src.mkdir()
            h, n = 720, 720*1280
            (src / 'labels.txt').write_text('0 0 0 0\n1 1 0 0\n2 2 0 0\n')
            (src / 'in.rgba').write_bytes(bytes(12*64*64))
            with (src / 'truth.rgba').open('wb') as out:
                for level in range(10, 71, 10):
                    out.write(bytes([level])*(4*n))
            for file in ('coverage.r8', 'id.bin'):
                (src / file).write_bytes(bytes(7*n))
            info = dict(height=h, size='64x64', frames=3, rate=3, warm=0, ticks=list(range(7)),
                        sha256={f.name: digest(f) for f in src.iterdir()})
            (src / 'manifest.json').write_text(json.dumps(info))
            worker = work / 'reverse'
            worker.write_text('''#!/usr/bin/env python3
from pathlib import Path
import sys
size = 4*720*1280
if Path(sys.argv[1]).read_bytes()[::size] != bytes([70, 40, 10]):
    raise ValueError('wrong endpoint order')
with Path(sys.argv[2]).open('wb') as out:
    for level in (60, 50, 30, 20):
        out.write(bytes([level])*size)
''')
            worker.chmod(0o700)
            dest = work / 'report'
            compare(src, dest, worker, worker, None, None, [3], reverse=True)
            with (dest / 'targets.csv').open() as stream:
                rows = list(csv.DictReader(stream))
            self.assertEqual(len(rows), 7)
            for row in rows:
                for field in ('e0', 'e1', 'scaled_residual0', 'scaled_residual1'):
                    self.assertEqual(row[field], '0')

    def test_rendered_metrics(self):
        # Last eight rows of a 32x24 clipped tile. One released object
        # pixel and one newly severe HUD pixel. At the top, vary which
        # endpoint covers the target, including barely visible coverage.
        with tempfile.TemporaryDirectory() as name:
            work = Path(name)
            src = work / 'inputs'
            src.mkdir()
            h, w = 1080, 1920
            n = h*w
            (src / 'labels.txt').write_text('0 0 0 0\n1 1 0 0\n')
            (src / 'in.rgba').write_bytes(bytes(8*64*64))
            (src / 'truth.rgba').write_bytes(bytes(3*n*4))
            coverage = bytearray(3*n)
            coverage[0:4] = bytes([1, 0, 127, 255])
            coverage[n:n+4] = bytes([255, 1, 1, 0])
            coverage[2*n:2*n+4] = bytes([0, 255, 255, 0])
            coverage[n*2-1] = 1
            (src / 'coverage.r8').write_bytes(coverage)
            ids = bytearray(3*n)
            ids[n-2] = 5
            (src / 'id.bin').write_bytes(ids)
            info = dict(height=h, size='64x64', frames=2, rate=2, warm=0, ticks=[0, 1, 2],
                        sha256={f.name: digest(f) for f in src.iterdir()})
            (src / 'manifest.json').write_text(json.dumps(info))
            worker = work / 'fake'
            worker.write_text('''#!/usr/bin/env python3
import sys
from pathlib import Path
out = Path(sys.argv[2])
data = bytearray(1080*1920*4)
if out.name == 'after.rgba':
    for row in range(8):
        index = len(data) - 4*(1920*row+32)
        data[index:index+128] = bytes([64, 64, 64, 0])*32
    data[-4] = 64
    data[-8:-4] = bytes(4)
else:
    data[-8] = 64
out.write_bytes(data)
''')
            worker.chmod(0o700)
            output = work / 'scores'
            compare(src, output, worker, worker, None, None, [2])
            with (output / 'targets.csv').open() as f:
                rows = list(csv.DictReader(f))
            target = {r['zone']:r for r in rows if r['phase']=='1'}
            row = target['all']
            self.assertEqual(int(row['fixed']), 1)
            self.assertEqual(int(row['added']), 255)
            self.assertEqual(int(row['changed']), 256)
            self.assertEqual(int(row['e1']), 255*64*3)
            self.assertEqual(int(row['q1']), 255*64*64*3)
            self.assertEqual(int(row['scaled_residual1']), 2*255*64*3)
            self.assertAlmostEqual(float(row['worst_tile']), (255*64*3-64)/(768*3))
            self.assertEqual((row['x'], row['y']), ("1888", "1056"))
            self.assertEqual(target['exposed']['fixed'], '1')
            self.assertEqual(target['hud']['added'], '1')
            self.assertEqual(target['halo']['pixels'], '8')
            self.assertEqual(sum(r['zone']=='hud' for r in rows), 3)
            self.assertEqual(target['hud_both']['pixels'], '1')
            self.assertEqual(target['hud_one']['pixels'], '2')
            self.assertEqual(target['hud_none']['added'], '1')
            self.assertEqual(target['vacated_hud']['pixels'], '1')
            check_hud(rows)
            target['hud_one']['scaled_residual0'] = '5'
            with self.assertRaisesRegex(ValueError, 'inconsistent HUD'):
                check_hud(rows)
            self.assertEqual(sum(r['zone']=='all' for r in rows), 3)
            with (src / 'coverage.r8').open('r+b') as stream:
                stream.write(b'!')
            with self.assertRaises(ValueError):
                fixture(src)


if __name__ == '__main__':
    unittest.main()
