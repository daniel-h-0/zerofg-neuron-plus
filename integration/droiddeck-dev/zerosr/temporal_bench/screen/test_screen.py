"""Independent checks of screen evidence and model serialization."""

import tempfile
import unittest
from dataclasses import replace
from pathlib import Path

import numpy as np

import numerals
from screen_features import (
    CHECK,
    PHASES,
    TRAIN,
    border_penalty,
    features,
    reduce_patches,
    view,
)
from weights import export


class Evidence(unittest.TestCase):
    def test_groups_do_not_include_review_scenes(self):
        self.assertEqual(len(set(TRAIN)), 76)
        self.assertFalse(set(TRAIN) & set(CHECK))
        self.assertEqual([x for x in TRAIN if x < 84 and x % 4 >= 2], [])

    def test_contiguous_2_by_2_taps(self):
        labels = np.zeros((1, 8), dtype="u1")
        patch = np.zeros((1, 4, 20, 20), dtype="u1")
        # The middle 4x4 cell contains four identical vertical edges.
        # Stable samples must span the edge. Repeating only black gives no evidence.
        patch[:, :, 8:12, 9:12:2] = 255
        q = reduce_patches(patch, labels)[0]
        np.testing.assert_equal(q[:8], [1, 1, 0, 0, 1, 1, 1, 1])
        self.assertEqual(q[8], 0)
        np.testing.assert_equal(q[12:], 0)
        patch[:, 1:] = 0
        q = reduce_patches(patch, labels)[0]
        np.testing.assert_equal(q[:8], [1, 1, 0.5, 0.5, 0, 0, 0, 0])
        self.assertAlmostEqual(q[8], 1 / 1.025, delta=0.001)
        # An edge last seen three frames back still counts as a prior edge.
        patch[:, 3] = patch[:, 0]
        patch[:, 0] = 0
        q = reduce_patches(patch, labels)[0]
        self.assertAlmostEqual(q[8], -1 / 1.025, delta=0.001)

    def test_cross_and_outer_bilinear_groups(self):
        samples = np.eye(25, dtype="f").reshape(25, 25, 1)
        values = view(samples)
        for i in range(25):
            y, x = divmod(i, 5)
            mid = x == 2 and y == 2
            ring = x != 2 and y != 2
            self.assertEqual(values[i, 0], mid)
            self.assertEqual(values[i, 1], 0.25 if abs(x - 2) + abs(y - 2) == 1 else 0.0)
            self.assertEqual(values[i, 2], 0.0625 if ring else 0.0)

    def test_phase_order_and_fixed_tap_disagreement(self):
        # A fixed +x gradient rejects the horizontal part of all three
        # phase differences. The missing fourth pair rotates with the source.
        patch = np.zeros((4, 4, 20, 20), dtype="u1")
        patch[:, :, :, 1::2] = 120
        labels = np.zeros((4, 8), dtype="u1")
        labels[:, 7] = np.arange(4)
        values = features(patch, labels)[:, :, 11]
        np.testing.assert_allclose(
            values,
            -np.array([6, 5, 6, 7])[:, None] / 12 * np.ones((1, 25)) * 120 / (120 + 0.025 * 255),
            atol=0.001,
        )
        labels[0, 7] = 4
        with self.assertRaises(ValueError):
            reduce_patches(patch, labels)
        with self.assertRaises(ValueError):
            reduce_patches(patch[:, :3], labels)

    def test_shader_phase_errors_match_older_jitters(self):
        for flip in (1, -1):
            phases = PHASES * (1, flip)
            for j in range(4):
                c, p, b, d = (phases[j - i] for i in range(4))
                # jsr_acc_errors packs current and previous phase errors.
                er = np.array(
                    [[c - phases[(j + k) % 4], p - phases[(j - 1 + k) % 4]] for k in range(1, 4)]
                )
                np.testing.assert_equal(-er[2, 1], b - p)
                np.testing.assert_equal(er[1, 0] - er[0, 0], d - b)

    def test_projected_gradients_reward_correct_offsets(self):
        # Follow the actual jitter so the average of every local gradient
        # predicts the change. Either orientation must survive all phases.
        labels = np.zeros((4, 8), dtype="u1")
        labels[:, 7] = np.arange(4)
        for axis in (0, 1):
            patch = np.empty((4, 4, 20, 20), dtype="u1")
            for j in range(4):
                for i in range(4):
                    ramp = 80 + (np.arange(20) % 2 - PHASES[j - i, axis]) * 80
                    patch[j, i] = ramp[:, None] if axis else ramp
            self.assertTrue(np.all(features(patch, labels)[:, :, 11] > 0.1))

    def test_moving_border_requires_local_evidence(self):
        x = np.zeros((6, 36), dtype="f")
        x[1:, 2] = 0.25
        x[1, 0] = 0.2  # strong new stroke
        x[2, 6] = 0.15  # repeated throughout
        x[3, 7] = 0.15  # stable in the last pair
        x[4, 12:] = 1  # confident neighbours only
        np.testing.assert_equal(border_penalty(x), [0, 0, 0, 0, 2, 2])

    def test_column_major_weights(self):
        shapes = [(24, 36), (8, 24), (1, 8)]
        state = {}
        for i, (m, n) in enumerate(shapes):
            state[f"{i * 2}.weight"] = np.arange(m * n, dtype="f").reshape(m, n)
            state[f"{i * 2}.bias"] = np.zeros(m, dtype="f")
        with tempfile.TemporaryDirectory() as d:
            p = Path(d) / "screen.npz"
            np.savez(p, **state)
            result = export(p)
            self.assertIn(
                "mat4(0.000000000e+00,3.600000000e+01,7.200000000e+01,1.080000000e+02", result
            )
            self.assertEqual(result.count("mat4("), 66)
            state["0.bias"][3] = np.nan
            np.savez(p, **state)
            with self.assertRaises(ValueError):
                export(p)
            del state["0.bias"]
            np.savez(p, **state)
            with self.assertRaises(ValueError):
                export(p)


class Numerals(unittest.TestCase):
    def test_positions_are_disjoint_and_paired(self):
        panels = numerals.layout(42)
        for scale in (1, 1.5):
            occupied = np.zeros((int(720 * scale), int(1280 * scale)), dtype="u1")
            for panel in panels:
                area = occupied[panel.rect(scale)]
                self.assertEqual(area.shape, (int(36 * scale), int(88 * scale)))
                self.assertFalse(area.any())
                area[:] = 1
        for ink in ("light", "dark"):
            for mode in numerals.MODES:
                self.assertEqual(sum(p.ink == ink and p.mode == mode for p in panels), 6)

    def test_integrals_and_projection_controls(self):
        panel = replace(numerals.layout(53)[0], mode="steady", value=8888, stroke=1.0, opacity=1.0)
        projected = replace(panel, mode="shift")
        for scale in (1, 1.5):
            mask = panel.mask(0, scale)
            # Four eights with 3 horizontal and 4 vertical bars, plus two dots.
            area = (4 * (3 * 10 + 4 * 6) + 2) * scale**2
            self.assertAlmostEqual(float(mask.sum()), area, places=3)
            np.testing.assert_equal(mask, projected.mask(0, scale))
            for shift in PHASES:
                moved = projected.mask(0, scale, shift)
                np.testing.assert_equal(panel.mask(0, scale, shift), mask)
                self.assertFalse(np.array_equal(moved, mask))
                self.assertAlmostEqual(float(moved.sum()), area, places=3)
        self.assertFalse(replace(panel, mode="pulse", phase=0).mask(2, 1).any())
        self.assertTrue(replace(panel, mode="pulse", phase=0).mask(3, 1).any())

    def test_reject_bad_ledger_before_rendering(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            (root / "labels.txt").write_text("0 0 -0.125 -0.375\n")
            with self.assertRaisesRegex(ValueError, "24 consecutive"):
                numerals.validate(root)

    def test_pooling_uses_previous_error_and_alpha(self):
        counter = replace(numerals.layout(53)[0], x=0, y=0, mode="step", ink="dark")
        raw = np.zeros((24, 54, 132, 4), dtype="u1")
        truth = np.zeros((24, 1, 54, 132, 3), dtype="u1")
        alpha = np.zeros(truth.shape[:-1], dtype="f")
        # The first scored pixel has a signed error of +64 after -255.
        # It disappears the next frame, leaving a red residual of 63.
        truth[13, 0, 0, 0, 0] = 255
        raw[14:16, 0, 0, 0] = [64, 63]
        alpha[14, 0, 0, 0] = 1
        raw[..., 3] = 255
        scores = numerals.measure_frames(raw, [counter], truth, alpha)
        self.assertEqual(scores["dark/step/on"], [1, 64, 319, 1, 4096])
        self.assertEqual(scores["dark/step/fresh"], scores["dark/step/on"])
        self.assertEqual(scores["dark/step/vacated"], [1, 63, 1, 0, 3969])
        self.assertEqual(scores["dark/step/ring"], [54 * 132 * 10 - 2, 0, 63, 0, 0])
