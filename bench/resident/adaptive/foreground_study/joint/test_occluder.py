"""Independent visibility controls, motion timing and typed input checks."""
import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

try:
    import numpy as np
except ImportError:
    np = None

from occluder import compose, expose, stage
from render import digest


@unittest.skipIf(np is None, 'extra visibility controls require NumPy')
class TestOccluder(unittest.TestCase):
    def setUp(self):
        self.frame = np.full((720, 1280, 4), 87, dtype='u1')

    def test_reveal_and_screen(self):
        for variant in (0, 1):
            a, b, c = [compose(self.frame, k, 4, 'slats', variant) for k in (0, 2, 4)]
            out, labels = b
            held = labels == 6
            self.assertTrue(held.any())
            self.assertTrue(np.all(out[..., 3] == 87))
            self.assertTrue(np.all(out[labels == 1] == 87))
            self.assertTrue(np.all(self.frame == 87))
            self.assertTrue(np.array_equal(held, a[1] == 6))
            self.assertTrue(np.array_equal(held, c[1] == 6))
            expose(labels, a[1], c[1])
            self.assertTrue((labels == 7).any())
            self.assertTrue(np.all(labels[held] == 6))
            self.assertTrue(np.all(out[labels == 7] == 87))
            self.assertTrue(np.all(labels[(a[1] == 2) & (c[1] == 2) & (labels != 2)] == 7))

    def test_transmission_and_edits(self):
        for kind, label, delta in [('glass', 3, 1), ('faint', 4, 3), ('cross', 5, 0)]:
            low, ids = compose(self.frame, 12, 4, kind, 0)
            high, _ = compose(self.frame + 16, 12, 4, kind, 0)
            self.assertTrue((ids == label).any())
            self.assertTrue(np.all(high[ids == label, :3] - low[ids == label, :3] == delta))
        for kind, missing in [('cut', 5), ('blind', 6)]:
            self.assertTrue((compose(self.frame, 16, 4, kind, 0)[1] == missing).any())
            self.assertFalse((compose(self.frame, 17, 4, kind, 0)[1] == missing).any())
        with self.assertRaises(ValueError):
            compose(self.frame, 0, 4, 'unknown', 0)

    def test_stream(self):
        with TemporaryDirectory() as path:
            root = Path(path)
            info = dict(frames=3, warm=0, rate=2, height=720, ticks=list(range(5)))
            manifest = root/'manifest.json'
            manifest.write_text(json.dumps(info))
            source = root/'real.rgba'
            with source.open('wb') as stream:
                for k in (1, 2, 3):
                    stream.write(self.frame + k)
            with (root/'truth.rgba').open('wb') as stream:
                for k in (13, 14, 15, 16, 17):
                    stream.write(self.frame + k)
            meta = dict(source_sha256=digest(manifest), real_sha256=digest(source),
                        coverage=dict(corrections=3))
            (root/'info.json').write_text(json.dumps(meta))
            with patch('occluder.fixture', return_value=info):
                stage(root, root, root/'out', 2, 'cross', 0)
                with self.assertRaises(FileExistsError):
                    stage(root, root, root/'out', 2, 'cross', 0)
                with self.assertRaises(ValueError):
                    stage(root, root, root/'other', 3, 'cross', 0)
            row = json.loads((root/'out/manifest.json').read_text())['cross_0_x2']
            self.assertEqual(row['frames'], 5)
            self.assertEqual(row['labels_sha256'], digest(root/'out/labels.bin'))
            self.assertEqual(row['rgba_sha256'], digest(root/'out/frames.rgba'))
            data = np.memmap(root/'out/frames.rgba', mode='r', dtype='u1', shape=(5, *self.frame.shape))
            self.assertEqual(list(data[:, 0, 0, 0]), [88, 101, 89, 103, 90])


if __name__ == '__main__':
    unittest.main()
