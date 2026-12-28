"""Distinguish excess fine texture and grids from missing reference structure."""

import copy
import json
import sys
import unittest
from pathlib import Path

try:
    import numpy as np
except ImportError:
    np = None

ROOT = Path(__file__).resolve().parents[2]
FILES = ROOT / "measurements/evidence/temporal"
if np is not None:
    sys.path.insert(0, str(ROOT / "temporal_bench"))
    try:
        import visible_detail as v
    finally:
        sys.path.pop(0)


@unittest.skipIf(np is None, "NumPy required")
class DisplayTests(unittest.TestCase):
    def test_signed_phase_split_keeps_original_reduction_order(self):
        blocks = np.zeros((1, 12, 12))
        blocks[0, 2, 2] = 1.75
        energy = v.td.energy(v.td.phase_residual(blocks, 2))
        self.assertEqual(v.td.lattice(blocks, 2), energy * 6 * 6)

    def test_odd_width_and_halo_match_quiet_definition(self):
        a = np.zeros((16, 53))
        a[0, 2] = 12
        a[1, -3] = 32.25
        a[8, 20] = 32
        np.testing.assert_array_equal(v.bands(a), [[0, 1, 0, 2]])
        np.testing.assert_array_equal(v.bands(a) == 0, v.td.quiet_tiles(a))

    def test_aligned_and_unaligned_terms_are_separate(self):
        ref = np.tile([1.0, -1.0, 1.0, -1.0], (3, 36))
        out = 1.5 * ref
        out[1] += np.tile([2.0, 2.0, -2.0, -2.0], 36)
        out[2] *= -1.0
        low, mid, high = map(v.metrics, v.frame_stats(np.arange(3), ref, out))
        self.assertEqual(low["aligned"], 150.0)
        self.assertEqual(low["other"], 0.0)
        self.assertEqual(low["excess"], 0.0)  # equality does not count
        self.assertEqual(mid["aligned"], 150.0)
        self.assertEqual(mid["other"], 2.0)
        self.assertEqual(mid["excess"], 100.0)
        self.assertEqual(high["aligned"], -150.0)
        self.assertEqual(high["error"], 2.5)
        with self.assertRaises(ValueError):
            v.metrics([1, 1, 1, 2, 0])

    def test_a_missing_grid_counts_as_error_only(self):
        y, x = np.indices((16, 28))
        z = (1.0 - 2 * (x % 2)) + 3.0 * y - x
        mask = np.ones((1, 2), dtype=bool)
        ref = v.phases(z, mask, 2)
        hist = v.History()
        for i in range(4):
            hist.add(i, mask, ref, ref * [0.0, 0.0, 0.0, 0.0])
        self.assertEqual(hist.errors, 2)
        self.assertEqual(hist.excess, 0)
        self.assertEqual(hist.peak, [-1.0, 3, 0, 0])

    def test_all_four_frames_must_be_quiet_on_the_same_tile(self):
        hist = v.History()
        empty = np.zeros((1, 2), bool)
        self.assertEqual(v.phases(np.zeros((16, 28)), empty, 3).shape, (0, 9))
        for i in range(6):
            mask = np.array([[i != 1, i != 4]])
            amplitudes = np.array([0.75, 0.4])[:, None]
            out = amplitudes * np.array([-1, 1, -1, 1])
            active = out[mask.ravel()]
            hist.add(i, mask, np.zeros_like(active), active)
        self.assertEqual(hist.windows, 2)
        self.assertEqual(hist.errors, 1)
        self.assertEqual(hist.excess, 2)
        self.assertEqual(hist.peak, [0.75, 5, 0, 0])


@unittest.skipIf(np is None, "NumPy required")
class VisibleArchiveTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.record = json.loads((FILES / "visible-detail-27.json").read_bytes())

    def test_join_to_verified_frames(self):
        rows = v.audit(self.record, FILES)
        self.assertEqual(len(rows), 24)
        self.assertEqual(
            sum(row[v.ROLES[0]]["bands"][0][0] for row in rows.values()), 1986624
        )
        for size in v.models.SIZES:
            block = [r for k, r in rows.items() if k.endswith(size)]
            self.assertEqual(len(block), 12)
            self.assertTrue(all(set(row) == set(v.ROLES) for row in block))

    def test_published_texture_and_persistence_comparison(self):
        rows = [r for k, r in self.record["rows"].items() if k.endswith("852x480")]

        def total(role, key):
            return sum(r[role][key] for r in rows)

        self.assertEqual(total("rgss-auto_full", "excess"), 332)
        self.assertEqual(total("rgss-full", "excess"), 330)
        self.assertEqual(total("rgss-r7_npu_reference", "errors"), 9090)
        for role, expected in (
            ("rgss-matched_gpu", 0.31),
            ("rgss-r7_gpu", 1.88),
            ("rgss-r7_npu_reference", 2.32),
        ):
            self.assertEqual(total(role, "windows"), 852967)
            self.assertEqual(total(role, "excess"), 0)
            high = np.sum([r[role]["bands"][2] for r in rows], axis=0)
            self.assertAlmostEqual(v.metrics(high)["excess"], expected, places=2)

    def test_malformed_measurements_fail(self):
        for mutation in ("peak", "grain", "counts", "identity"):
            with self.subTest(mutation), self.assertRaises(ValueError):
                record = copy.deepcopy(self.record)
                trial = next(iter(record["rows"].values()))["rgss-r7_gpu"]
                if mutation == "peak":
                    trial["peak"][1] = v.models.FIRST
                if mutation == "grain":
                    trial["bands"][0][2] += 100.0
                if mutation == "counts":
                    trial["errors"] = trial["windows"] + 1
                if mutation == "identity":
                    record["detail"] = "f" * 64
                v.audit(record, FILES)
