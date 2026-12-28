"""Reproduce the frame comparisons that distinguish glints from real motion."""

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
        import highlight_pairs as pairs
        import hud_regions as hud
        import phase_trace as trace
        import slow_surface as slow
    finally:
        sys.path.pop(0)


@unittest.skipIf(np is None, "NumPy required")
class HighlightTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.run5 = pairs.load(FILES / "highlights-27.json")
        cls.placement = json.loads((FILES / "placement-26.json").read_bytes())
        cls.previous = json.loads((FILES / "sparse-26.json").read_bytes())

    def test_bias_is_observation_only_and_edge_really_moves(self):
        # A zero-noise centre reference must keep the first three patches
        # steady and include the movement, flashing and red/blue shift.
        x, y = np.meshgrid(np.arange(80), np.arange(48))
        base = 112.0 + 0.07 * x + 0.13 * y
        rng = np.random.default_rng(87)
        for index in range(12):

            def sample(t, *, clean=True, index=index):
                return slow.signal(index, t, x, y, base, rng, 138, clean)

            still = sample(19)
            if index < 3:
                np.testing.assert_array_equal(still, sample(20))
                self.assertGreater(np.abs(sample(19, clean=False) - still).mean(), 0.4)
            else:
                self.assertGreater(np.max(np.abs(still - sample(20))), 0.01)
        with self.assertRaises(ValueError):
            slow.draw(slow.PANEL, 0, 138)
        with self.assertRaises(ValueError):
            slow.draw(slow.PANEL, -1, 138, truth=True)

    def test_shading_repair_has_motion_controls(self):
        def values(arm):
            source = self.run5["slow"][arm]["cases"]
            self.assertEqual(len(source), 20)
            return np.array([v["metrics"] for v in source.values()])[:, :, :2]

        for arm in ("gpu", "npu"):
            new = values(arm + "-new")
            delta = new - values(arm + "-before")
            self.assertTrue((delta[:, :3].mean((0, 1)) < [-0.27, -0.54]).all())
            self.assertLess(delta[:, 3:9].max(), 0.01)
            # A real pulse with nearly the same period is still a loss.
            self.assertGreater(new[:, 9, 0].mean(), values("full")[:, 9, 0].mean())

    def test_patch_order_and_peak_locations(self):
        local = self.run5["local"]
        canopy, sky = local["regions"]
        self.assertEqual(canopy["box"], [947, 713, 970, 749])
        self.assertEqual(sky["box"], [1316, 370, 1428, 431])
        for arm in pairs.follow.ROUTES:
            self.assertLess(canopy["scores"][arm][1], 0.065)
            self.assertLess(sky["scores"][arm][0], 0.61)
            for size, y in [("1280x720", 708), ("1136x639", 744), ("960x540", 768)]:
                result = local["sizes"][size]
                record = result["worst_before"]["surround-phase-change"][arm]
                self.assertEqual(record["clip"], "live-ac7i_k1")
                self.assertEqual(record["xy"], [948, y])
                at = pairs.tiles.FIELDS.index("change")
                values = record["metrics"]
                after = values["after-" + arm][at]
                self.assertLess(after, values["jitter-full"][at])
                self.assertLess(after, 0.16 * values[arm][at])

    def test_reject_changed_slow_reply(self):
        trial = copy.deepcopy(self.run5)
        rows = trial["slow"]["npu-new"]["cases"]
        first, second, *_ = rows.values()
        first["packet"] = second["packet"]
        with self.assertRaisesRegex(ValueError, "unpaired slow motion"):
            pairs.check_slow(trial, self.placement, self.previous)

    def test_phase_before_and_after_are_counted_separately(self):
        self.assertEqual(
            trace.score("3001300", "0001111", trace.LOCK + 3),
            [1, 4, 3, 0, 0, 2, 1, 1, 3, 1],
        )
        for sequence in ("1", "0124", "0123 "):
            with self.assertRaises(ValueError):
                trace.score(sequence, "0123", trace.LOCK)

    def test_all_phase_votes(self):
        counters, differences = trace.audit_data(self.run5, FILES)
        summary = trace.totals(counters)
        self.assertEqual(summary["streams"], 2582)
        self.assertEqual(summary["votes"], 93207)
        self.assertEqual(summary["wrong"], 2258)
        self.assertEqual(
            [entry[2:4] for entry in differences],
            [("forest_p120", 35), ("forest_p120", 36)],
        )
        for _, _, _, _, old, new, expected in differences:
            self.assertNotEqual(old, new)
            self.assertEqual(new, expected)

    def test_changed_phase_or_unreported_failure_is_detected(self):
        for field in ("changes", "exceptions"):
            data = copy.deepcopy(self.run5)
            data["phases"][field].pop(next(iter(data["phases"][field])))
            with self.assertRaisesRegex(ValueError, "different .* decisions"):
                trace.audit_data(data, FILES)
        data = copy.deepcopy(self.run5)
        data["phases"]["changes"]["2582"] = "0123"
        with self.assertRaisesRegex(ValueError, "unknown trace"):
            trace.audit_data(data, FILES)

    def test_actual_panel_windows_require_unmodified_votes(self):
        rows = self.run5["automatic"]
        self.assertEqual(len(rows), 24)
        for arm in ("gpu", "npu_reference"):
            old, failed, revised = (
                np.array([r[arm][profile][2] for r in rows.values()])
                for profile in pairs.AUTOMATIC
            )
            self.assertGreater((failed / old - 1)[:, 2].max(), 0.03)
            self.assertLess((revised / old - 1)[:, 2].max(), 0.00013)
        data = copy.deepcopy(self.run5)
        entry = next(iter(data["automatic"].values()))["gpu"]["after"]
        entry[1] = str((int(entry[1][0]) + 1) % 4) + entry[1][1:]
        with self.assertRaisesRegex(ValueError, "automatic phases changed"):
            pairs.check_phases(data, self.previous)

    def test_wrong_patch_or_mask_rejected(self):
        old = json.loads((FILES / "surface-local-27.json").read_bytes())
        trial = copy.deepcopy(self.run5)
        report = trial["local"]["sizes"]["1280x720"]
        summary = report["surface"]["surround-phase-grid"]
        summary["count"] -= 1
        with self.assertRaisesRegex(ValueError, "different selection"):
            pairs.check_locations(trial, old)
        summary["count"] += 1
        at = report["worst_before"]["surround-phase-grid"]["jitter-gpu"]["xy"]
        at[0] += 12
        with self.assertRaises(ValueError):
            pairs.check_locations(trial, old)

    def test_first_scored_hud_frame_uses_only_one_predecessor(self):
        image = np.zeros((3, *hud.DIMS, 4), "u1")
        display = image.copy()
        display[0, :, :, :3] = 90
        display[1, :, :, :3] = 6
        display[2, :, :, :3] = 4
        scores = hud.score(image, display, start=2)
        np.testing.assert_allclose(scores, np.tile([4, 2, 0, 4], (len(hud.NAMES), 1)))
        with self.assertRaises(ValueError):
            hud.score(image, display, start=0)

    def test_resampled_display_regions_reproduce_whole_image(self):
        data = hud.load(FILES / "overlay-27.json")
        runs = data["1278x718"]["rgss"]
        for arm in ("gpu", "npu"):
            contrast = (
                np.array(runs["r5-" + arm]["scores"]) - runs["r3-" + arm]["scores"]
            )
            self.assertGreater(contrast[-3, 0], 0.2)
            self.assertLess(abs(contrast[-2, 0]), 0.01)
        entry = copy.deepcopy(runs["r5-npu"])
        entry["scores"][0][0] -= 1
        with self.assertRaisesRegex(ValueError, "pooled measurements"):
            hud.check_regions(entry)

    def test_worst_resampled_recording_is_visible_despite_the_mean(self):
        parent, controls, _ = pairs.surface_pairs.load(FILES / "placement-26.json")
        for arm in ("gpu", "npu"):
            names, rows = pairs.recording_scores(self.run5, parent, controls, arm)
            self.assertEqual(len(names), 96)
            d = 100 * (rows["trial"] / rows["r3"] - 1)
            self.assertEqual(names[np.argmax(d[:, 0])], ("aceapproach", "1278x718"))
            self.assertLess(d[:, 0].mean(), 0.12)
            self.assertGreater(d[:, 0].max(), 3.4)
            self.assertEqual(
                (rows["trial"][:, 0] < rows["full_jitter"][:, 0]).sum(), 95
            )


if __name__ == "__main__":
    unittest.main()
