"""Test extinction, recovery, subpixel light sampling and matched HUD evidence."""

import copy
import hashlib
import json
import math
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
    sys.path.insert(0, str(ROOT / "tests/resolve"))
    try:
        import replay_shader_checks as controls
        import extinction_pairs as evidence
        import point_chart as chart
        import point_pairs as pairs
    finally:
        del sys.path[:2]


@unittest.skipIf(np is None, "NumPy required")
class PointChartTests(unittest.TestCase):
    def test_pixel_integral_against_gaussian_cdf(self):
        samples = np.arange(-20, 21) / 16
        for width in chart.SIGMA:
            z = math.sqrt(2) * width
            expected = np.array(
                [
                    math.sqrt(math.pi / 2)
                    * width
                    * (math.erf((x + 0.5) / z) - math.erf((x - 0.5) / z))
                    for x in samples
                ]
            )
            np.testing.assert_allclose(
                chart.psf(samples, width, True), expected, atol=1e-9, rtol=0
            )

    def test_centred_input_matches_the_reference_pixel_centres(self):
        image, labels = chart.generate(chart.PANEL, 44771, False)
        self.assertEqual(labels, chart.ledger(False))
        self.assertTrue(all(v.endswith(" 0 0") for v in labels.splitlines()))
        ref = chart.generate(chart.PANEL, 44771, False, reference=True)
        np.testing.assert_allclose(chart.crops(image) - 128, ref, atol=0.50001, rtol=0)
        self.assertTrue((ref[list(chart.OFF), :, 3] == 0).all())
        self.assertTrue((np.max(np.abs(ref[list(chart.ON), :, 3]), (-1, -2)) > 0).all())
        self.assertTrue(np.array_equal(ref[0, :, 0], ref[-1, :, 0]))

    def test_signed_extinction_and_recovery_are_separate(self):
        seed = 44771
        ref = chart.generate(chart.PANEL, seed, False, reference=True)
        self.assertTrue((ref < 0).any() and (ref > 0).any())
        # Make one residual of each polarity at switch-off, then dim
        # every returning point by half. Other columns should be exact.
        _, polarity, *_ = chart.spots(seed)
        patch = ref.astype("f8") + 128
        for frame in chart.OFF:
            patch[frame, :, 3, :, :, 16, 16] += polarity[:, 3] * 9
        patch[list(chart.ON), :, 3] -= 0.5 * ref[list(chart.ON), :, 3]
        values = chart.score(patch, seed)
        pairs.check_scores(values)
        for row in values:
            for entry in row[:3]:
                self.assertEqual(entry[0], 0)
                self.assertEqual(entry[2:], [0] * 4)
            self.assertEqual(row[3][6:9], [9, 0, 0])
            self.assertLess(row[3][-1], 0)

    def test_no_cross_mode_ledger_and_no_invalid_width(self):
        frames, ledger = chart.generate((143, 82), 90497, True)
        t = [s.split() for s in ledger.splitlines()]
        self.assertEqual(frames.shape, (chart.FRAMES, 82, 143, 4))
        np.testing.assert_allclose(np.array(t, dtype=float)[:4, 2:], chart.JITTER)
        for size in ((0, 24), (240, 0), (500, 900)):
            with self.assertRaises(ValueError):
                chart.generate(size, 90497, False)
        with self.assertRaises(ValueError):
            chart.generate((256, 144), 90497, False, average=True)

    def test_switch_only_columns_and_finite_values(self):
        scores = [
            [[0.0] * (10 if k == "blink" else 6) for k in chart.MOTION]
            for _ in chart.SIGMA
        ]
        pairs.check_scores(scores)
        for index, value in ((0, -1), (5, np.nan), (7, -1), (9, np.inf)):
            invalid = copy.deepcopy(scores)
            invalid[0][3][index] = value
            with self.assertRaises(ValueError):
                pairs.check_scores(invalid)
        scores[0][0].append(11)
        with self.assertRaises(ValueError):
            pairs.check_scores(scores)


@unittest.skipIf(np is None, "NumPy required")
class ExtinctionTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        def read(name):
            return json.loads((FILES / name).read_bytes())

        cls.trial = evidence.load(FILES / "extinction-27.json")
        cls.base = read("placement-26.json")
        cls.old = read("highlights-27.json")
        cls.sparse = read("sparse-26.json")
        cls.overlay = read("overlay-27.json")["cases"]
        cls.chains = {
            "full": cls.base["files"]["full_jitter"],
            "r5": cls.old["files"]["chain"],
            "sparse": cls.sparse["systems"]["sparse"]["executable"],
            "r6": cls.trial["files"]["chain"],
        }

    def test_live_history_shader_matches_replayed_revision(self):
        for k, name in (
            ("shader", "jsr_acc_half.frag"),
            ("header", "jsr_acc_half_frag.h"),
        ):
            blob = (ROOT / "compositor" / name).read_bytes()
            # The R6 study used the stock path. The optional post
            # branches extend the same source, with a separate header.
            digest = hashlib.sha256(controls.stock(blob) if k == "shader" else blob).hexdigest()
            self.assertEqual(self.trial["files"][k], digest)

    def test_wrong_mode_packet_or_source_cannot_change_the_comparison(self):
        for key in ("labels", "worker", "source"):
            table = copy.deepcopy(self.trial["points"])
            table["jitter"]["90497"]["npu-r6"]["cases"]["384x216"][key] = "a" * 64
            with self.assertRaisesRegex(ValueError, "different input"):
                pairs.check(table, self.chains, self.base["files"]["worker"])
        table = copy.deepcopy(self.trial["points"])
        table["single"]["44771"]["gpu-r6"]["cases"]["512x288"]["output"] = "b" * 64
        with self.assertRaisesRegex(ValueError, "single-frame"):
            pairs.check(table, self.chains, self.base["files"]["worker"])

    def test_blink_improvement_survives_fresh_positions(self):
        for arm in ("gpu", "npu"):
            for seeds in (tuple(chart.NOISE), (90497, 56493, 22961)):
                before, after = [
                    pairs.means(self.trial["points"], "jitter", arm + v, seeds)
                    for v in ("-r5", "-r6")
                ]
                self.assertTrue((after[:3] < before[:3]).all())
                self.assertLess(after[6], before[6] / 2)
                self.assertLess(abs(after[9]), abs(before[9]))

    def test_canopy_sky_and_quiet_surrounds_on_both_routes(self):
        local = self.trial["local"]
        crops = {r["clip"]: r for r in local["regions"]}
        canopy = crops["live-ac7k_w1"]
        sky = crops["live-ac7j_p1"]
        self.assertEqual(canopy["box"], [947, 713, 970, 749])
        self.assertEqual(sky["box"], [1316, 370, 1428, 431])
        for arm in ("jitter-gpu", "jitter-npu"):
            self.assertLess(canopy["scores"][arm][1], 0.065)
            fine, _, _, change, *_ = sky["scores"][arm]
            self.assertLess(fine, 0.600)
            self.assertLess(change, 1.115)
            # Do not infer an all-surface win from the two reported crops.
            key = arm + "/jitter-full"
            for size, row in local["sizes"].items():
                for mask in ("surround-quiet-high", "surround-phase-grid"):
                    base, current = row["surface"][mask]["pairs"][key]["rms"]
                    self.assertLess(current, base)
                entire = row["surface"]["all-phase-grid"]
                full, revision = entire["pairs"][key]["rms"]
                self.assertEqual(revision > full, size == "960x540")

    def test_inconsistent_motion_or_automatic_phase_rejected(self):
        data = copy.deepcopy(self.trial)
        sample = next(iter(data["automatic"].values()))
        votes = sample["gpu"][1]
        sample["gpu"][1] = str((int(votes[0]) + 1) % 4) + votes[1:]
        with self.assertRaisesRegex(ValueError, "phases changed"):
            evidence.check_controls(data, self.old, self.base, self.sparse)
        sample["gpu"][1] = votes
        sample["maps"] = "a" * 64
        with self.assertRaisesRegex(ValueError, "motion reference"):
            evidence.check_controls(data, self.old, self.base, self.sparse)

    def test_hud_recovery_is_checked_separately_from_full_frame(self):
        for arm in ("gpu", "npu"):
            before = self.overlay["1278x718"]["rgss"]
            ref = np.array(before["r3-" + arm]["scores"][-3][:2])
            bad = np.array(before["r5-" + arm]["scores"][-3][:2])
            fixed = np.array(
                self.trial["hud"]["1278x718"]["rgss"][arm]["scores"][-3][:2]
            )
            self.assertTrue((bad - ref > 0.2).all())
            np.testing.assert_allclose(fixed, ref, atol=0.006, rtol=0)
        data = copy.deepcopy(self.trial)
        data["hud"]["853x480"]["rgss"]["npu"]["output"] = "5" * 64
        with self.assertRaisesRegex(ValueError, "different HUD"):
            evidence.check_overlays(data, self.base, self.overlay)


if __name__ == "__main__":
    unittest.main()
