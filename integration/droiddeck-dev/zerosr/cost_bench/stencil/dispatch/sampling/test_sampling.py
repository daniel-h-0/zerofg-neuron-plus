"""Protect the original box arithmetic, clamp footprint and all recorded controls."""
import json
import math
from pathlib import Path
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import cleanup
import sampling_probe as probe
from sampling_report import ARMS


def f32(value):
    return struct.unpack('f', struct.pack('f', value))[0]


class Sampling(unittest.TestCase):
    def test_wrong_stage_count_fails_before_link(self):
        with tempfile.TemporaryDirectory() as temp:
            work = Path(temp)
            with self.assertRaisesRegex(ValueError, 'missing stage'):
                probe.table(work, work, work / 'shader.h', ARMS['loop'],
                            variant=lambda *_: {}, nstages=2)
            self.assertFalse((work / 'shader.h').exists())

    def test_ordered_box(self):
        original = """void main() {
    if (pc.a.z != 0) {
        for (int j = 2; j <= 6; ++j)
          for (int k = 2; k <= 6; ++k) s += dec(tile[ly + j][lx + k]);
    }
}"""
        edited = cleanup.edit(original, probe.change, unroll=True)
        expected = [f's += dec(tile[ly + {j}][lx + {k}]);' for j in range(2, 7) for k in range(2, 7)]
        self.assertEqual([line.strip() for line in edited.splitlines() if 's +=' in line], expected)
        for flag in (False, True):
            fixed = cleanup.edit(original, probe.change, unroll=flag, fixed=True)
            self.assertIn('const int filterMode = 1;', fixed)
            self.assertIn('#define filterMode pc.a.z', fixed)
            self.assertIn('if (filterMode != 0)', fixed)
            self.assertEqual(fixed.count('pc.a.z'), 1)
        with self.assertRaises(ValueError):
            cleanup.edit(original.replace('k <= 6', 'k <= 7'), probe.change, unroll=True)

    def test_module_counts_and_predecoded_negative(self):
        for study in ARMS:
            expected = probe.receipt(study)
            signed = set()
            for arm, hashes in expected.items():
                self.assertEqual(len(hashes), 4 if study == 'shade' else 2)
                signed.update(hashes.values())
            self.assertEqual(len(signed), len(ARMS[study]) * (4 if study == 'shade' else 2))
        self.assertEqual(probe.receipt('box')['duo'], probe.receipt('loop')['duo'])
        self.assertEqual(probe.receipt('box')['open'], probe.receipt('loop')['open'])
        with self.assertRaises(ValueError):
            probe.packet('box')
        changed = json.loads((probe.HERE / 'box-negative.json').read_text())
        self.assertEqual(sum(c['phases'] for c in changed), 559)
        self.assertEqual(sum(c['changed_pixels'] for c in changed), 1095)
        self.assertEqual(sum(c['changed_phases'] for c in changed), 262)
        self.assertEqual(max(c['maximum_byte'] for c in changed), 1)

    def test_clamp_index_and_zero_coefficients(self):
        # For a gather halfway between centers the top-left tap
        # remains floor(p - .5), including when a warp leaves the image.
        for width in (1, 4, 66, 67, 80, 97, 137, 173, 720, 811, 1080, 1280, 1609, 1920, 16384):
            for first in range(-64, width + 64):
                u = f32((first + 1) / width)
                gathered = math.floor(f32(u * width) - 0.5)
                self.assertEqual(gathered, first)
        for off in (0.0, -0.0):
            self.assertEqual(off * (-.5 + off * (1 - .5 * off)), 0)
            self.assertEqual(off * off * (-.5 + .5 * off), 0)

    def test_exact_observation_coverage_and_packet_identity(self):
        controls = {}
        for study in ('loop', 'shade'):
            packet = probe.HERE / (study + '.sha256')
            self.assertEqual(probe.build.digest(packet), probe.packet(study))
            inputs = {name: sha for sha, name in (line.split() for line in packet.read_text().splitlines())
                      if not name.startswith('fg-')}
            self.assertEqual(len(inputs), 4)
            if controls:
                self.assertEqual(inputs, controls)
            controls = inputs
            data = json.loads((probe.HERE / (study + '-software.json')).read_text())
            self.assertEqual(len(data), 14)
            self.assertEqual(sum(r['rounds'] * r['phases'] for r in data), 1999)
            self.assertEqual({r['mode'] for r in data if r['kind'] == 'edge'},
                             {'DIRECT', 'COMPAT', 'TRANSFER', 'PACKED'})

    def test_first_cell_rejected_and_no_eligible_survivors(self):
        import failed_cell
        row = json.loads((probe.HERE / 'loop-rejected.json').read_text())
        driver, height, _, csv, log = failed_cell.PINS['loop']
        self.assertEqual((row['driver'], row['height'], row['csv'], row['log']), (driver, height, csv, log))
        values = row['rejected_cell']
        fixed = values['fixed']
        self.assertEqual((fixed['changed_phases'], fixed['changed_pixels'], fixed['maximum']), (58, 100, 1))
        for arm in ('open', 'both'):
            self.assertEqual(values[arm]['changed_pixels'], 0)
            self.assertGreater(values[arm]['warm_ms'], 0)

    def test_every_color_order_and_factor_regressed(self):
        from select_synthetic import select
        path = probe.HERE / 'shade-device.json'
        self.assertEqual(probe.build.digest(path),
                         '0be4d10f8dcca9ed52b760057dc86180b58c675520cce11b9a02cd7fe0efc29c')
        rows = json.loads(path.read_text())
        result = select(rows, ARMS['shade'][1:])
        self.assertEqual(result, json.loads((probe.HERE / 'shade-selection.json').read_text()))
        self.assertIsNone(result['pick'])
        for row in rows:
            for arm in ARMS['shade'][1:]:
                all_pairs = row[arm]['all']
                for fld in ('ordinary_first', 'trial_first', 'first', 'retry', 'paired', 'four_round_paired'):
                    self.assertGreater(all_pairs[fld], 0)
                for factor in ('2', '3', '4'):
                    self.assertGreater(row[arm][factor]['paired'], 0)


if __name__ == '__main__':
    unittest.main()
