"""Indexed readbacks must preserve the chosen camera time and exposure."""

import importlib
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2] / "spatial"
try:
    importlib.import_module("numpy")
except ImportError:
    quality = None
else:
    with patch.dict(sys.modules), patch.object(sys, "path", [str(ROOT), *sys.path]):
        quality = importlib.import_module("resize_quality")


@unittest.skipIf(quality is None, "camera offsets require NumPy")
class ResizeQuality(unittest.TestCase):
    def test_adaptive_hold_and_frame_phase(self):
        for hold in range(8):
            slots = quality.schedule(hold)
            self.assertEqual(len(slots), 64)
            self.assertEqual(slots[40:], [1] * 24)
            self.assertNotEqual(slots[39], slots[40])
            before = list(quality.offsets(slots, False))
            after = list(quality.offsets(slots, True))
            self.assertTrue(all(any(p) for p in before))
            self.assertEqual(before[:16], after[:16])
            if hold:
                self.assertEqual(after[16], (0, 0))
                self.assertEqual(after[17 : 16 + hold], before[17 : 16 + hold])
                self.assertEqual(after[16 + hold : 40], [(0, 0)] * (24 - hold))
            else:
                self.assertEqual(before[:40], after[:40])
            n = max(1, hold)
            self.assertEqual(after[40 : 40 + n], [(0, 0)] * n)
            self.assertEqual(after[40 + n :], before[40 + n :])
        with self.assertRaises(ValueError):
            quality.schedule(8)

    def test_offsets_keep_the_longest_short_stay_until_a_full_ring(self):
        slots = [0] * 8 + [1] * 4 + [2] * 2 + [3] * 8 + [4] * 6
        actual = [i for i, p in enumerate(quality.offsets(slots, True)) if not any(p)]
        self.assertEqual(actual, [8, 12, 13, 14, 15, 16, 17, 22])

    def test_indexed_bank_keeps_time_across_resizes(self):
        shapes = [(1, 1), (2, 1)]
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            for w, h in shapes:
                for shifted in (0, 1):
                    frames = b"".join(
                        bytes([i + 100 * shifted]) * (4 * w * h) for i in range(64)
                    )
                    (folder / f"{w}x{h}-{shifted}").write_bytes(frames)
            slots = quality.schedule(0)
            quality.assemble(
                folder, folder, shapes, slots, quality.offsets(slots, True)
            )
            data = (folder / "in.rgba").read_bytes()
            labels = (folder / "labels.txt").read_text().splitlines()
            self.assertEqual(len(data), 64 * 12)
            self.assertEqual(data[39 * 4 : 40 * 4], bytes([139]) * 4)
            self.assertEqual(data[256 + 40 * 8 : 256 + 41 * 8], bytes([40]) * 8)
            self.assertEqual(data[256 + 41 * 8 : 256 + 42 * 8], bytes([141]) * 8)
            self.assertEqual(labels[40], "40 1 0 0")

    def test_reject_missing_inactive_or_incorrect_history(self):
        slots = quality.schedule(0)
        shifts = list(quality.offsets(slots, True))
        rows = [f"{i} {i % 4} 0 {max(0, i - 46)} 300 0 0 2" for i in range(64)]
        self.assertEqual(sum(quality.locks("\n".join(rows), slots, shifts)), 17)
        for i, replacement in (
            (40, "40 0 0 1 300 0 0 2"),
            (50, "50 2 0 4 300 0 1 2"),
            (61, "61 1 0 14 300 0 0 2"),
            (63, ""),
        ):
            changed = rows.copy()
            changed[i] = replacement
            with self.assertRaises(ValueError):
                quality.locks("\n".join(changed), slots, shifts)
