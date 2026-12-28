"""Check cache-profile agreement, timing evidence and stream packing offline."""
import gzip
import hashlib
from importlib.util import find_spec
import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

from app_witness import STAGES, check, pack, paired, read_expected, write_expected
from render import digest


class TestAppWitness(unittest.TestCase):
    def test_chained_endpoints(self):
        with TemporaryDirectory() as folder:
            root = Path(folder)
            source = root / 'real.rgba'
            size = 1280*720*4
            source.write_bytes(b'A'*size + b'B'*size + b'C'*size)
            info = dict(scene='test', height=720, frames=3, fps=40, seed=10, warm=0)
            manifest = root / 'manifest.json'
            manifest.write_text(json.dumps(info))
            meta = dict(source_sha256=digest(manifest), real_sha256=digest(source),
                        coverage=dict(corrections=3))
            (root / 'info.json').write_text(json.dumps(meta))
            packed = root / 'input.gz'
            with patch('app_witness.fixture', return_value=info):
                cases = pack(packed, 720, [(root, root, 3, 0, 2)])
                self.assertFalse(cases['pair_0_3']['continued'])
                self.assertTrue(cases['pair_1_3']['continued'])
                with gzip.open(packed, 'rb') as data:
                    self.assertEqual(data.read(8), b'AGF1' + bytes([1, 40, 3, 2]))
                    self.assertEqual(data.read(), source.read_bytes())
                with self.assertRaises(ValueError):
                    pack(root / 'long.gz', 720, [(root, root, 3, 1, 2)])
                with source.open('r+b') as data:
                    data.write(b'!')
                with self.assertRaises(ValueError):
                    pack(root / 'bad.gz', 720, [(root, root, 3, 1, 1)])

    @unittest.skipUnless(find_spec('numpy'), 'layer controls require NumPy')
    def test_layered_endpoints(self):
        import numpy as np
        from occluder import compose

        with TemporaryDirectory() as folder:
            root = Path(folder)
            info = dict(scene='scene', height=720, frames=7, fps=60, seed=7, warm=1, rate=2)
            manifest = root / 'manifest.json'
            manifest.write_text(json.dumps(info))
            data = np.stack([np.full((720, 1280, 4), 30+i, dtype='u1') for i in range(7)])
            source = root / 'real.rgba'
            data.tofile(source)
            meta = dict(source_sha256=digest(manifest), real_sha256=digest(source),
                        coverage=dict(corrections=7))
            (root / 'info.json').write_text(json.dumps(meta))
            packed = root / 'input.gz'
            base = (root, root, 2, 4, 2)
            with patch('app_witness.fixture', return_value=info):
                cases = pack(packed, 720, [base, (*base, 'cut', 1), (*base, 'held', 0)])
                for kind, variant in [('glass', 2), ('held', 1), ('unknown', 0)]:
                    with self.assertRaises(ValueError):
                        pack(root / f'{kind}.gz', 720, [(*base, kind, variant)])
            clip = [compose(data[i], 2*(i-1), 2, 'cut', 1)[0].tobytes() for i in (4, 5, 6)]
            with gzip.open(packed) as src:
                self.assertEqual(src.read(5), b'AGF1' + bytes([3]))
                for stream in [data[4:].tobytes(), b''.join(clip), data[4].tobytes()*3]:
                    self.assertEqual(src.read(3), bytes([60, 2, 2]))
                    self.assertEqual(src.read(len(stream)), stream)
                self.assertFalse(src.read())
            self.assertEqual(cases['pair_2_2']['clip'], 'scene_cut_1')
            self.assertEqual(cases['pair_3_2']['endpoints_sha256'], hashlib.sha256(clip[1]+clip[2]).hexdigest())
            self.assertEqual(cases['pair_4_2']['endpoints_sha256'], cases['pair_5_2']['endpoints_sha256'])
            self.assertTrue(cases['pair_5_2']['continued'])
            self.assertEqual(digest(source), meta['real_sha256'])

    def test_expected_digest(self):
        with TemporaryDirectory() as folder:
            root = Path(folder)
            (root / 'kit').mkdir()
            cases = {'720': {}}
            pin = write_expected(root, cases)
            path = root / 'expected.json'
            self.assertEqual(pin, digest(path))
            self.assertEqual(read_expected(path, pin), cases)
            with self.assertRaises(ValueError):
                read_expected(path, '0' * 64)
            path.write_text('{}')
            with self.assertRaises(ValueError):
                read_expected(path)
            # Older kits had no embedded digest. Explicit pins still apply.
            (root / 'kit' / 'expected.json.sha256').unlink()
            self.assertEqual(read_expected(path), {})
            with self.assertRaises(ValueError):
                read_expected(path, pin)

    def test_pair_medians(self):
        cases = {'1080': {'pair_0_3': dict(
            prior=['a', 'b'], candidate=['a', 'c'], prior_cut=0, candidate_cut=0,
            fps=40, gap=3, clip='pan', start=9, continued=True)}}
        rows = []
        for profile in ('default', 'pair'):
            for arm, times in [('prior', [24, 25, 36]), ('candidate', [28, 20, 19])]:
                for t in times:
                    samples = {k+'_ticks': (t * 19200 if k == 'draw' else 0) for k in STAGES}
                    rows.append(dict(height=1080, cache=profile, pair='pair_0_3', arm=arm,
                                     call_ms=t + (1 if profile == 'pair' else 0), **samples))
        regular, shared = paired(cases, rows)
        self.assertEqual((regular['cache'], regular['samples'], regular['period_ms']), ('default', 3, 25))
        self.assertEqual((regular['prior_peak_ms'], regular['prior_over_period']), (36, 1))
        self.assertEqual((shared['candidate_call_ms'], shared['prior_over_period']), (21, 2))
        self.assertEqual((shared['delta_call_ms'], shared['delta_draw_ms']), (-5, -5))
        self.assertEqual((shared['clip'], shared['changed_phases']), ('pan', 1))
        self.assertNotIn('available_ms', regular)
        limited, cached = paired(cases, rows, reserve_ms=1)
        self.assertEqual((limited['period_ms'], limited['available_ms']), (25, 24))
        self.assertEqual((limited['prior_over_available'], cached['prior_over_available']), (2, 3))
        self.assertEqual(limited['prior_over_period'], 1)
        self.assertEqual(limited['candidate_over_available'], 1)
        for reserve in (-.5, 25, 26, float('nan'), float('inf')):
            with self.assertRaises(ValueError):
                paired(cases, rows, reserve_ms=reserve)

    def test_both_profiles(self):
        with TemporaryDirectory() as folder:
            log = Path(folder) / 'app.log'
            case = dict(prior=['00'], candidate=['01'], prior_cut=0, candidate_cut=0,
                        gap=2, start=14, fps=60, continued=False)
            cases = {'720': {'pair_0_2': case}}
            lines = []
            for arm in ('prior', 'candidate'):
                k = f'{arm} 720 pair_0_2'
                for lease, prefix in enumerate(('', 'pair_')):
                    lines += [f'{prefix}frame {k} 0 1 {case[arm][0]}', f'{prefix}decision {k} 0',
                              f'{prefix}time {k} 0 1 1000 900 0 6 0',
                              f'detail {k} {lease} 1 1100 1 1 1 1 1 1',
                              f'{prefix}complete {arm} 720 0']
            good = '\n'.join(lines)+'\n'
            log.write_text(good)
            self.assertEqual(len(check(cases, [log], 1)), 4)
            with self.assertRaises(ValueError):
                check(cases, [log], 2)
            for old, new in [('pair_frame prior', 'frame prior'), ('1 01', '1 00'),
                             ('pair_complete candidate', 'invalid candidate'), ('1100', '800'),
                             ('1100 1 1', '1100 2 1'), ('detail prior', 'missing prior')]:
                log.write_text(good.replace(old, new))
                with self.assertRaises(ValueError):
                    check(cases, [log], 1)


if __name__ == '__main__':
    unittest.main()
