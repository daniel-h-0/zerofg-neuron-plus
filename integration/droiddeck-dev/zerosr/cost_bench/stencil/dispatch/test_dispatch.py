"""Check generated timing fixtures and the scrubbed recorded measurements offline."""

import hashlib
import json
import struct
import unittest
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from dispatch_option import HERE, verify_inputs  # noqa: E402
from rebuild import BUILD_IDS, verify_elf  # noqa: E402
from scores import ARMS, FIELDS, reference, validate  # noqa: E402


def fixtures(mode, height):
    recording = height == 720 and mode == 'shaders'
    ref = reference(mode, 'turnip', height)
    result = []
    for clip in range(20 if recording else 1):
        for r in range(4 if mode == 'shaders' else 6):
            for (i, phase), (pair, start, factor, case, a, b, out) in ref.items():
                if recording and i // 8 != clip:
                    continue
                if mode == 'shaders':
                    rotation = (i + 1 + r // 2) % 6
                    arms = ARMS[rotation:] + ARMS[:rotation]
                    for slot, arm in enumerate(reversed(arms) if r % 2 else arms):
                        ms = 200 if r in (0, 3) else (10 if arm == 'ref' else 9)
                        row = [18, height, i, r, pair, start, factor, phase, int(r == 3), slot, arm,
                               a, b, out, out, 0, 0, 0, ms]
                        result.append(dict(zip(FIELDS[mode], map(str, row), strict=True)))
                else:
                    n = factor - 1
                    cuts = [(32 if height == 720 else 36) * n, 8 * n + 2]
                    ns = [50000000, 30000000] if r in (0, 5) else [60000, 45000]
                    row = [18, height, r, i, case, pair, factor, phase, int(r % 2 != i % 2), int(r == 5),
                           a, b, out, out, *cuts, *cuts, *ns, 4, 4.2]
                    result.append(dict(zip(FIELDS[mode], map(str, row), strict=True)))
    return result


class Dispatch(unittest.TestCase):
    def test_sources(self):
        verify_inputs()
        modules = json.loads((HERE / 'modules.json').read_text())
        self.assertEqual(tuple(modules), ARMS)
        self.assertEqual(len({sha for group in modules.values() for sha in group.values()}), 18)
        for name, sha in modules['combo'].items():
            self.assertEqual(sha, modules['agree' if name.startswith('df_final') else 'packed'][name])

    def test_packed_counts(self):
        # Four overlapping length-nine binary windows draw from twelve bits.
        for bits in range(4096):
            packed = sum((bits & mask).bit_count() << (8 * i)
                         for i, mask in enumerate((511, 1022, 2044, 4088)))
            for i in range(4):
                horizontal = sum((bits >> (i + j)) & 1 for j in range(9))
                self.assertEqual((packed >> (8 * i)) & 255, horizontal)
                self.assertEqual(((9 * packed) >> (8 * i)) & 255, 9 * horizontal)

    def test_shortcuts_preserve_thresholds(self):
        for a in (.5, 1, 1.5):
            for b in (.5, 1, 1.5):
                for mismatch in (34.99, 35, 35.01):
                    ordinary = mismatch > 35 or min(a, b) > 1
                    for drop in (False, True):
                        x, y = a, 0 if a <= 1 else b
                        if drop and mismatch > 35:
                            x = y = 0
                        self.assertEqual(mismatch > 35 or min(x, y) > 1, ordinary)

    def test_note_only(self):
        note = struct.pack('<III4s', 4, 20, 3, b'GNU\0')
        ident = bytes.fromhex(BUILD_IDS['shaders', 720])
        data = bytearray(bytes(0x320) + note + ident + b'module')
        sha = hashlib.sha256(data).hexdigest()
        self.assertEqual(verify_elf(data, 'shaders', 720, sha), 'exact ELF')
        data[0x330] ^= 1
        self.assertIn('build ID', verify_elf(data, 'shaders', 720, sha))
        for index in (0, 0x320, 0x32f, 0x344, -1):
            corrupt = data.copy()
            corrupt[index] ^= 1
            with self.assertRaises(ValueError):
                verify_elf(corrupt, 'shaders', 720, sha)

    def test_pair_weights(self):
        for h in (720, 1080):
            shader = validate(fixtures('shaders', h), 'shaders', 'turnip', h)
            for arm in ARMS[1:]:
                timed = shader[arm]['all']['gpu_ms']
                self.assertEqual(timed['paired'], -1)
                self.assertEqual(timed['pairs'], 320 if h == 720 else 106)
                self.assertEqual(timed['faster'], timed['pairs'])
                self.assertEqual(timed['p90_after'], 9)
                self.assertEqual(timed['ordinary_first'], timed['trial_first'])
            desc = validate(fixtures('descriptor', h), 'descriptor', 'turnip', h)
            self.assertEqual(desc['writes_per_pair'][4], [96 if h == 720 else 108, 26])
            timed = desc['descriptor']['all']
            self.assertEqual(timed['cpu_us']['pairs'], 212)
            self.assertEqual(timed['cpu_us']['paired'], -15)
            self.assertEqual(timed['cpu_us']['p90_after'], 45)
            self.assertEqual(timed['gpu_ms']['paired'], .2)

    def test_recorded_measurements(self):
        raw = (HERE / 'hardware.json').read_bytes()
        self.assertEqual(hashlib.sha256(raw).hexdigest(),
                         '290ab101b52b5151181ecf5da67ab72ecd0a39f8c01de4bdefde4439b7c37630')
        hardware = json.loads(raw)
        for mode, count in (('shaders', 80), ('descriptor', 32)):
            report = hardware[mode]
            self.assertEqual(report['packet'], hashlib.sha256((HERE / (mode + '.sha256')).read_bytes()).hexdigest())
            self.assertEqual(report['changed_pixels'], 0)
            self.assertEqual(len(report['timings']), count)
            rows = [dict(zip(report['columns'], r, strict=True)) for r in report['timings']]
            self.assertEqual(len({tuple(r[:5]) for r in report['timings']}), count)
            for item in report['sources']:
                n = item['pairs'] * (item['rounds'] - 2)
                for row in rows:
                    if (item['driver'], item['height']) == (row['driver'], row['height']) and row['factor'] == 'all':
                        self.assertEqual(row['pairs'], n)
        combo = [dict(zip(hardware['shaders']['columns'], r, strict=True))
                 for r in hardware['shaders']['timings'] if r[2:4] == ['combo', 'all']]
        self.assertEqual(sum(r['faster'] for r in combo), 848)
        self.assertEqual(sum(r['pairs'] for r in combo), 852)
        for r in combo:
            self.assertLess(max(r['ordinary_first'], r['trial_first'], r['p90_paired']), 0)

    def test_joint_recordings_and_negative_controls(self):
        import joined

        joined.inputs()
        raw = (HERE / 'joined-results.json').read_bytes()
        self.assertEqual(hashlib.sha256(raw).hexdigest(),
                         '27a6ee6aa515f7358d22c38e031334f435ce59a1f3ea5a8d60c89365937519af')
        results = json.loads(raw)
        self.assertEqual(len(results), 4)
        self.assertEqual(sum(r['joined']['all']['gpu_ms']['faster'] for r in results), 841)
        for r in results:
            self.assertEqual(r['joined']['pixels'], 0)
            self.assertEqual(r['joined']['all']['gpu_ms']['pairs'], 212)
            self.assertEqual(len(r['extra']), 14)
            driver, h = r['driver'], r['height']
            lines = [','.join(map(str, ['joined', joined.DRIVER[driver], h, row[0], i % 7,
                                         (2, 4, 3, 4, 4, 4, 3)[i % 7], *row[2:]]))
                     for i, row in enumerate(r['extra'])]
            self.assertEqual(joined.extras(lines, driver, h), r['extra'])
            for field, replacement in [(1, '42'), (3, '1'), (4, '6'), (6, '1'), (8, '9'), (10, 'nan')]:
                parts = lines[0].split(',')
                parts[field] = replacement
                with self.assertRaises(ValueError):
                    joined.extras([','.join(parts), *lines[1:]], driver, h)
            with self.assertRaises(ValueError):
                joined.extras(lines[:-1], driver, h)

    def test_bad_schedule(self):
        for mode, field, value in [('descriptor', 'old_calls', '0'), ('descriptor', 'new_writes', '4'),
                                   ('descriptor', 'new_cpu_ns', '0'), ('descriptor', 'candidate', '0'),
                                   ('descriptor', 'first', '1'), ('shaders', 'ms', 'nan'),
                                   ('shaders', 'crcA', '0'), ('shaders', 'ref', '1'),
                                   ('shaders', 'slot', '1'), ('shaders', 'arm', 'ref'),
                                   ('shaders', 'driver', '8'), ('shaders', 'abandon', '1')]:
            rows = fixtures(mode, 1080)
            rows[0][field] = value
            with self.subTest(mode=mode, field=field), self.assertRaises(ValueError):
                validate(rows, mode, 'turnip', 1080)
        for mode in ('shaders', 'descriptor'):
            rows = fixtures(mode, 720)
            with self.assertRaises(ValueError):
                validate(rows[1:], mode, 'turnip', 720)
            row = next(r for r in rows if r['phase'] == '2')
            row['ms' if mode == 'shaders' else 'new_cpu_ns'] = '123'
            with self.assertRaises(ValueError):
                validate(rows, mode, 'turnip', 720)


if __name__ == '__main__':
    unittest.main()
