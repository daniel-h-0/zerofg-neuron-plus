#!/usr/bin/env python3
"""Check ordinary worker identity and the two paths through a plan and color crossover."""
import csv
import json
from pathlib import Path
import tempfile
import unittest

from effects import effects, verify
from render import digest
from repaint import compare

HERE = Path(__file__).resolve().parent


class Repaint(unittest.TestCase):
    def test_cross(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            src = root/'fixture'
            src.mkdir()
            n = 1280*720
            low, high = (bytes([c, c, c, 255])*n for c in (20, 100))
            (src/'labels.txt').write_text('0 0 0 0\n1 1 0 0\n')
            (src/'in.rgba').write_bytes(bytes(8*64*64))
            (src/'truth.rgba').write_bytes(low*3)
            for file in ('coverage.r8', 'id.bin'):
                (src/file).write_bytes(bytes(3*n))
            info = dict(height=720, size='64x64', frames=2, rate=2, warm=0, ticks=[0, 1, 2],
                        sha256={f.name: digest(f) for f in src.iterdir()})
            (src/'manifest.json').write_text(json.dumps(info))
            ordinary = dict(fixture=info, reverse=False)
            for name, image in (('before', low), ('after', high)):
                folder = root/name
                folder.mkdir()
                data = folder/'real.rgba'
                data.write_bytes(image*2)
                meta = dict(real_sha256=digest(data), source_sha256=digest(src/'manifest.json'))
                (folder/'info.json').write_text(json.dumps(meta))
                (folder/'expected.rgba').write_bytes(image)
                ordinary[name] = dict(input=meta, output_sha256={'2': digest(folder/'expected.rgba')})
            (root/'info.json').write_text(json.dumps(ordinary))
            dest = root/'crossed'
            compare(src, dest, HERE.parent.parent, root/'before', root/'after', [2])
            verify(dest, root)
            real, generated = list(effects(dest, ['all']))
            self.assertEqual(real[2:6], ['real', 'all', 2, 2*n])
            self.assertEqual(generated[2:6], ['generated', 'all', 1, n])
            self.assertEqual(generated[6:14], [0, 80, 0, 80, 0, n, 0, n])
            ordinary['after']['output_sha256']['2'] = '0'*64
            (root/'info.json').write_text(json.dumps(ordinary))
            with self.assertRaisesRegex(ValueError, 'ordinary output'):
                verify(dest, root)
            with (dest/'both.csv').open('a') as stream:
                stream.write('\n')
            with self.assertRaisesRegex(ValueError, 'measurement'):
                verify(dest, None)

    def test_interaction(self):
        # Each input gets credit for half of the interaction. Relative
        # to a direct delta of 12, fixed-plan draws change by 3 and 5.
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            for file, a, b in [('both', 10, 22), ('render_before', 10, 13),
                               ('render_after', 17, 22)]:
                with (root/(file+'.csv')).open('w') as stream:
                    row = dict(gap=2, start=0, phase=1, zone='hud', pixels=1, worst_tile=0, x=0, y=0)
                    for i, value in enumerate([a, b]):
                        row['e'+str(i)] = 3*value
                        row['q'+str(i)] = 3*value**2
                        row['severe'+str(i)] = 0
                        row['scaled_residual'+str(i)] = 6*value
                    log = csv.DictWriter(stream, fieldnames=row)
                    log.writeheader()
                    log.writerow(row)
            [result] = list(effects(root, ['hud']))
            self.assertEqual(result[6:10], [10, 22, 8, 4])
            self.assertEqual(result[14:18], [10, 22, 8, 4])


if __name__ == '__main__':
    unittest.main()
