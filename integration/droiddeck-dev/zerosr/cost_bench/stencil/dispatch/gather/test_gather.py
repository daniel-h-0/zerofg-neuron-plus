"""Verify every active shared slot, numerical hazard, input pin and host outcome."""
import json
import math
from pathlib import Path
import struct
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from gather_probe import ARMS, HERE, build, receipt


def f32(x):
    return struct.unpack('f', struct.pack('f', x))[0]


def coordinate(origin, scale, width):
    return f32((origin / scale + 0.5) / width)


class Gather(unittest.TestCase):
    def test_preserve_integer_boundary(self):
        # At this normalized coordinate a float product can round down.
        # Choosing an integer address in advance would always give 13.
        self.assertEqual(math.floor(f32(coordinate(26, 2, 49) * 49) - 0.5), 12)
        for scale in (4, 8):
            for extent in (137, 173, 720, 811, 1080, 1280, 1609, 1920):
                size = (extent + scale - 1) // scale
                for x in range(extent):
                    index = x // scale * scale
                    representative = index + (scale // 2 if x % scale else 0)
                    a, b = coordinate(x, scale, size), coordinate(representative, scale, size)
                    if x % scale == 0:
                        self.assertEqual(a, b)
                    self.assertEqual(math.floor(f32(a * size) - 0.5), math.floor(f32(b * size) - 0.5))

    def test_exact_cover(self):
        for scale in (4, 8):
            lanes = {lane for lane in range(32) if scale == 4 or (lane & 10) == 0}
            used = set()
            for x in range(8):
                for y in range(8):
                    for d in range(2):
                        def cell(q):
                            if scale == 4:
                                return (q >> 2) * 2 + int((q & 3) != 0)
                            return int(q != 0)

                        lane = d * 16 + cell(y) * 4 + cell(x)
                        self.assertIn(lane, lanes)
                        self.assertEqual(lane // 16, d)
                        coords = [(lane & 3) * (scale // 2), ((lane >> 2) & 3) * (scale // 2)]
                        for old, new in zip((x, y), coords):
                            self.assertEqual(old // scale, new // scale)
                            self.assertEqual(old % scale == 0, new % scale == 0)
                        used.add(lane)
            self.assertEqual(used, lanes)
            self.assertEqual(len(lanes) * 3, 96 if scale == 4 else 24)

    def test_control_and_software(self):
        direct, grouped = receipt(True), receipt()
        self.assertEqual(tuple(grouped), ARMS)
        for arm in ARMS:
            self.assertEqual(grouped[arm] == direct[arm], arm in ('duo', 'late'))
        path = HERE / 'grouped-software.json'
        self.assertEqual(build.digest(path), 'fd5e950d28f20efab072b1d2ec10eda29d1b141f2c846638d78b8664ba05352d')
        positive = json.loads(path.read_text())
        self.assertEqual(sum(r['rounds'] * r['phases'] for r in positive), 1999)
        self.assertEqual([(r['width'], r['height']) for r in positive if 'width' in r],
                         [(811, 173), (1609, 137)])
        path = HERE / 'integer-negative.json'
        self.assertEqual(build.digest(path), '0b5547c14c29d20d9064a13b230e875570806240ea6455944129d34223f771a3')
        negative = json.loads(path.read_text())
        self.assertEqual(sum(r['changed_pixels'] for r in negative), 1726385)
        self.assertEqual(sum(r['changed_phases'] for r in negative), 438)
        self.assertEqual(sum(r['changed_pixels'] for r in negative if r['height'] == 80), 0)
        self.assertGreater(sum(r['changed_pixels'] for r in negative if r['height'] == 67), 0)

    def test_packet_inputs(self):
        def shared(path):
            return [row for row in path.read_text().splitlines() if '  fg-' not in row]

        self.assertEqual(shared(HERE / 'gather.sha256'), shared(HERE.parent / 'camera/lens.sha256'))

    def test_recorded_driver_pair(self):
        path = HERE / 'grouped-device.json'
        self.assertEqual(build.digest(path), '48b8de50477e88fcf88a4af588af54170951aacb50d9e232e5b68f36eaf12b96')
        rows = json.loads(path.read_text())
        self.assertEqual(len(rows), 4)
        self.assertTrue(all(r['phases'] == 105 and r['rounds'] == 4 for r in rows))
        for name, fast, four in zip(ARMS[1:], (48, 1, 0), (16, 0, 0), strict=True):
            group = [r[name]['all'] for r in rows]
            self.assertEqual(sum(r['faster'] for r in group), fast)
            self.assertEqual(sum(r['four_round_faster'] for r in group), four)
            for key in ('paired', 'ordinary_first', 'trial_first', 'four_round_paired'):
                self.assertGreater(min(r[key] for r in group), 0)


if __name__ == '__main__':
    unittest.main()
