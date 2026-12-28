"""Keep every historical input and both driver selections pinned."""
import hashlib
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent))
import eco_probe as probe
from cache_probe import restore_whole


class Combo(unittest.TestCase):
    def test_pinned_control_programs(self):
        hashes, earlier = probe.pins(), probe.prior_pins()
        self.assertEqual(hashes.keys(), earlier.keys())
        self.assertEqual({key for key in hashes if hashes[key] != earlier[key]}, {'lean-720', 'lean-1080'})
        selected = json.loads((probe.ROOT / 'app/gpu/dispatch.json').read_text())
        self.assertEqual(selected['after'], probe.ECO)
        self.assertEqual(selected['lean'], probe.LEAN)
        self.assertEqual(selected['duo'], '8aaaf7a27f7f4eaffc89ce30c2341a7ac88d43eafde8a530702eb3c44113d95b')
        self.assertNotIn('search', selected)
        self.assertNotIn('center', selected)

    def test_both_drivers_and_complete_restarts(self):
        source = probe.HERE / 'eco-device.json'
        self.assertEqual(hashlib.sha256(source.read_bytes()).hexdigest(),
                         'e008d286540dd97d8e7124328a88e2e24d4458a964fd13120016f857db92a455')
        rows = json.loads(source.read_text())
        previous = json.loads((probe.HERE / 'quiet-device.json').read_text())
        self.assertEqual(len(rows), 4)
        for row, other in zip(rows, previous, strict=True):
            for field in ('driver', 'height', 'fingerprints', 'base_files'):
                self.assertEqual(row[field], other[field])
            self.assertEqual(len(row['signatures']), 21)
            self.assertEqual(len(row['peer_bytes']), 21)
            self.assertEqual(len(row['fingerprints']), 8)
            migrated = row['migration']
            self.assertEqual(migrated['before'], row['base_files'][0])
            self.assertGreater(migrated['saved'], migrated['before'])
            self.assertLess(max(row['lean_files']), min(row['base_files']))
            for paired in row['paired']['combined_ms'].values():
                self.assertEqual(len(paired['trials']), 3)
                self.assertLess(paired['median'], 0)

    def test_reject_old_packet_and_altered_binary(self):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            with mock.patch.object(probe, 'HERE', root):
                for changed in (False, True):
                    packet = Path(__file__).with_name('quiet.sha256' if not changed else 'eco.sha256')
                    (root / 'eco.sha256').write_bytes(packet.read_bytes() + (b'x' if changed else b''))
                    with self.assertRaisesRegex(ValueError, 'packet'):
                        probe.pins()

    def test_reject_wrong_or_overlapping_recovery(self):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            original = root / 'current'
            original.mkdir()
            with self.assertRaisesRegex(ValueError, 'fresh output'):
                restore_whole(original, original / 'next')
            with self.assertRaisesRegex(ValueError, 'camera and startup'):
                restore_whole(original, root / 'next')
            self.assertFalse((root / 'next').exists())
            self.assertFalse(any(original.iterdir()))


if __name__ == '__main__':
    unittest.main()
