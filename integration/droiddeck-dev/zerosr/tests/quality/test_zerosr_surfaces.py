"""Independent probes for aliasing, temporal noise and loss of detail in ZeroSR."""

import sys
import unittest
from pathlib import Path

try:
    import numpy as np
except ImportError:
    np = None

if np is not None:
    sys.path.insert(
        0,
        str(
            Path(__file__).resolve().parents[2] / "temporal_bench"
        ),
    )
    try:
        import phase_motion as motion
        import surface_chart as chart
        import surface_local as local
        import surface_tiles as tiles
    finally:
        sys.path.pop(0)


@unittest.skipIf(np is None, "NumPy required")
class SurfaceTests(unittest.TestCase):
    def test_a_real_pulse_can_look_like_phase_dependent_shading(self):
        # These two fields present identical pixels for two different
        # target sequences. No local observation alone can separate them.
        for t, difference in enumerate([-14, 4, -6, 16]):
            raw = motion.draw((384, 216), t, False)
            truth = motion.draw(chart.PANEL, t, True)
            np.testing.assert_array_equal(raw[:72, :96], raw[72:144, -96:])
            a = truth[:144, :192, :3].astype(int)
            b = truth[144:288, -192:, :3].astype(int)
            np.testing.assert_array_equal(b - a, difference)
        with self.assertRaises(ValueError):
            motion.draw((384, 216), 0, True)

    def test_lighting_anchors_are_outside_the_measurement(self):
        def frame(t, anchor):
            return motion.draw(chart.PANEL, t, True, light=True, anchor=anchor)

        plain, framed = frame(0, False), frame(0, True)
        self.assertFalse(np.array_equal(plain, framed))
        # Matched targets give zero even when every cell border differs.
        shape = (motion.WARMUP + 2, *plain.shape)
        a = np.broadcast_to(plain, shape)
        b = np.broadcast_to(framed, shape)
        np.testing.assert_array_equal(motion.measure(a, b), 0)
        self.assertFalse(np.array_equal(frame(1, False), plain))
        with self.assertRaises(ValueError):
            motion.measure(a[:-1], b[:-1])

    def test_reveal_and_chroma_are_independent_errors(self):
        ref = np.full((motion.WARMUP + 2, 432, 768, 4), 96, "u1")
        ref[-1, 144:288, :192, :3] = 64
        out = ref.copy()
        out[: motion.WARMUP] = 0
        out[-1, 144:288, :192, :3] = 68
        out[-2:, 144:288, 192:384, 0] += 5
        out[-2:, 144:288, 192:384, 2] -= 5
        score = motion.measure(out, ref)
        self.assertEqual(score.shape, (len(motion.REGIONS), len(motion.FIELDS)))
        np.testing.assert_allclose(score[4], [np.sqrt(8), 4, 0, 0, 4, 4], atol=1e-6)
        np.testing.assert_array_equal(score[5], [0, 0, 0, 10, 0, 0])
        np.testing.assert_array_equal(score[:4], 0)

    def test_chart_replay_rejects_missing_labels_and_mixed_routes(self):
        rgba = np.zeros((8, 32, 32, 4), "u1")
        with self.assertRaisesRegex(ValueError, "labelled"):
            chart.render(None, rgba, "0 0 0 0\n", True)
        with self.assertRaisesRegex(ValueError, "GPU control"):
            chart.render(None, rgba, "", True, worker="worker", full=True)
        with self.assertRaisesRegex(ValueError, "requires a jitter sequence"):
            chart.render(None, rgba, "0 0 0 0\n" * 8, False, history=Path("unused"))

    def test_inspection_detects_a_three_pixel_grid_and_preserves_phase(self):
        x = np.tile([100, 104, 96], 5)
        a = np.broadcast_to(x[None, None, :, None], (8, 14, 15, 3)).copy()
        a[4] = 100
        high, grid, colour, change, current, fifth = tiles.inspection(a)
        self.assertAlmostEqual(grid, np.sqrt(7 / 8 * (3**2 + 3**2) / 3))
        self.assertEqual(colour, 0)
        self.assertGreater(change, 0)
        self.assertGreater(high, 0)
        self.assertEqual((current, fifth), (0, 0))
        with self.assertRaises(ValueError):
            tiles.inspection(a[:7])

    def test_phase_projection_removes_the_jitter_of_a_plane(self):
        y, x = np.indices((24, 32))
        # A projected slope varies slightly between camera samples. Putting
        # the four intercepts at the same point must undo that variation.
        offsets = [(3, -1), (-3, 1), (1, 3), (-1, -3)] * 2
        source = np.stack([127 + 0.5 * (x - u / 8) - (y - v / 8) for u, v in offsets])
        plane = tiles.projection(source, 1, (48, 36))
        np.testing.assert_allclose(plane[..., [0, 1, 3, 4]], 0, atol=2e-5)
        self.assertFalse(tiles.screens(plane)[1].any())
        biased = source + np.array([5, -3, 3, -5] * 2)[:, None, None]
        fields = tiles.projection(biased, 1, (48, 36))
        np.testing.assert_allclose(fields[..., 4], 10, atol=2e-5)
        self.assertTrue(tiles.screens(fields)[1].all())
        biased[4:] += 8
        self.assertFalse(tiles.screens(tiles.projection(biased, 1, (48, 36)))[1].any())
        for problem in (source[:4], source[:, :16], source * np.nan):
            with self.assertRaises(ValueError):
                tiles.projection(problem, 1, (48, 36))

    def test_grid_matches_modulo_grouping_and_rejects_dc(self):
        rng = np.random.default_rng(239)
        samples = rng.normal(size=(2, 7, 12, 12))
        for stride, size in [(3, (1280, 720)), (2, (960, 540))]:
            groups = samples.reshape(2, 7, 12 // stride, stride, 12 // stride, stride)
            expected = np.var(groups.mean(axis=(-4, -2)), axis=(-2, -1))
            np.testing.assert_allclose(tiles.grid(samples, size), expected, atol=2e-7)
            self.assertLess(tiles.grid(np.full((12, 12), 137.0), size), 1e-9)
        self.assertEqual(tiles.columns(960, 1920).shape, (12, 2))
        # A single diagonal carrier on an odd, non-square grid.
        y, x = np.indices((12, 12))
        signal = np.cos(2 * np.pi * (1136 * x / 1920 + 639 * y / 1080))
        self.assertAlmostEqual(tiles.grid(signal, (1136, 639)), signal.var(), places=6)
        self.assertAlmostEqual(tiles.grid(signal, (1920, 1080)), 0)

    def test_surround_keeps_centres_and_rejects_adjacent_edges(self):
        # Tile 1 spans source columns 6..11 at 2x. The extra two
        # samples reach an edge at column 12. Tile 3 stays clear.
        source = np.full((8, 30, 30, 3), 104, dtype="u1")
        source[1::2] -= 8
        source[:, :, 12] = 248
        groups, inside = local.masks(source, 0, (60, 60))
        self.assertTrue(groups[1, 2, 1])
        self.assertFalse(inside[1, 2, 1])
        self.assertTrue(inside[1, 2, 3])
        self.assertFalse(inside[:, [0, -1]].any())
        self.assertFalse(inside[:, :, [0, -1]].any())
        self.assertFalse((inside & ~groups).any())
        plane = np.broadcast_to(np.arange(29), (8, 25, 29))
        fields = tiles.projection(plane, 2, (48, 48), surround=True)
        self.assertEqual(fields.shape, (2, 2, 6))
        np.testing.assert_allclose(fields[..., 2], 1.0)
        np.testing.assert_allclose(fields[..., 5], 10.0)

    def test_compare_tiles_keeps_ties_and_locations(self):
        result = local.compare(
            np.array([0, 4, 25]),
            np.array([9, 4, 16]),
            np.array(["left", "middle", "right"]),
            np.array([[0, 12], [12, 0], [24, 12]]),
        )
        self.assertEqual([result[k] for k in ("lower", "equal", "higher")], [1, 1, 1])
        self.assertEqual(result["over_0.25"], 1)
        self.assertEqual(
            result["largest_delta"], {"clip": "right", "xy": [24, 12], "rms": [4, 5]}
        )
        with self.assertRaisesRegex(ValueError, "paired locations"):
            local.compare(
                np.zeros(1), np.zeros(2), np.array(["left"]), np.zeros((1, 2))
            )

    def test_frame_change_cycle_and_empty_selection(self):
        frames = np.full((8, 24, 24, 3), 64, dtype=np.uint8)
        mask = np.zeros((3, 2, 2), dtype=bool)
        mask[0] = True
        mask[1, 0, 1] = True
        frames[1::2] += 3
        rows = tiles.measure(frames, mask, (16, 16))
        self.assertEqual(rows, [[4, 0, 0, 36, 0, 0], [1, 0, 0, 9, 0, 0], [0] * 6])
        scores = tiles.observations(frames, mask, (16, 16))
        self.assertEqual(scores.shape, (4, 5))
        totals = np.asarray(rows)[:, 1:]
        local.check_scores(scores, mask.reshape(3, -1), totals)
        scores[1, 2] += 1
        with self.assertRaisesRegex(ValueError, "disagree"):
            local.check_scores(scores, mask.reshape(3, -1), totals)
        frames[4:] += 2
        self.assertEqual(tiles.measure(frames, mask, (16, 16))[0][-1], 16)
        with self.assertRaises(ValueError):
            tiles.measure(frames[:7], mask, (16, 16))
        with self.assertRaises(ValueError):
            tiles.measure(frames[:, :20], mask, (16, 16))

    def test_noise_has_no_credit_for_alignment(self):
        dims = (256, 144)
        target = chart.field(dims, dims)
        exact = np.repeat(target[None], 8, axis=0)
        scores = chart.score(exact, target, inset=6)
        np.testing.assert_allclose(scores[..., :3], 0, atol=1e-6)
        np.testing.assert_allclose(scores[2:, :, 4], 1, atol=1e-6)
        reduced = chart.score(0.5 * exact + 64, target, inset=6)
        np.testing.assert_allclose(reduced[2:, :, 4], 0.5, atol=2e-5)
        noisy = exact.copy()
        noise = np.random.default_rng(2).normal(size=target.shape[:2])
        noisy[::2] += noise[..., None]
        noisy[1::2] -= noise[..., None]
        scored = chart.score(noisy, target, inset=6)
        self.assertTrue((scored[..., 2] > 1).all())
        np.testing.assert_allclose(scored[2:, :, 4], 1, atol=2e-5)
        self.assertTrue((scored[2:, :, 5] > 0.5).all())

    def test_chart_keeps_offsets_and_random_noise_separate(self):
        for temporal in (False, True):
            first, ledger = chart.generate((180, 102), (256, 144), temporal)
            repeat, _ = chart.generate((180, 102), (256, 144), temporal)
            np.testing.assert_array_equal(first, repeat)
            self.assertEqual(len(ledger.splitlines()), 23)
            np.testing.assert_array_equal(first[0, :20], first[4, :20])
            self.assertEqual(np.array_equal(first[0, :20], first[1, :20]), not temporal)
            self.assertFalse(np.array_equal(first[0, 30:45], first[4, 30:45]))


if __name__ == "__main__":
    unittest.main()
