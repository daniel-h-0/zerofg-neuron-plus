"""Exercise scale-conditioned training on a tiny, locally generated patch bank."""

import importlib.util
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

SPATIAL = Path(__file__).resolve().parents[2] / "spatial"


@unittest.skipUnless(
    importlib.util.find_spec("torch") and importlib.util.find_spec("numpy"),
    "needs the ZeroSR training environment",
)
class Distillation(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        import numpy as np
        import torch

        torch.set_num_threads(1)
        # Only the training scripts use unqualified sibling imports.
        names = ("curve", "distill", "export", "fit", "htp", "knots", "parity", "patches", "qat", "train")
        previous = {k: sys.modules.pop(k) for k in names if k in sys.modules}
        try:
            with patch.object(sys, "path", [str(SPATIAL), *sys.path]):
                import distill
                import parity
        finally:
            for name in names:
                sys.modules.pop(name, None)
            sys.modules.update(previous)
        cls.np, cls.torch, cls.d = np, torch, distill
        cls.parity = parity

    def test_spatial_replay_detects_single_byte_change_across_batches(self):
        image = self.parity.pattern(64, 48, 100)
        calls = []

        def echo(args, cwd, **options):
            work = Path(cwd)
            count = len((work / "labels.txt").read_text().splitlines())
            calls.append(count)
            data = bytearray((work / "in.rgba").read_bytes())
            self.assertEqual(len(data), count * image.nbytes)
            if len(calls) == 4:
                data[17] ^= 1
            (work / "o.rgba").write_bytes(data)

        with patch.object(self.parity.subprocess, "run", side_effect=echo):
            pixels = self.parity.replay("chain", image, 64, 48, repeat=33)
            self.np.testing.assert_array_equal(pixels, image[..., :3])
            with self.assertRaisesRegex(ValueError, "frame 32"):
                self.parity.replay("chain", image, 64, 48, repeat=33)
        self.assertEqual(calls, [32, 1, 32, 1])

    def model(self, shape):
        net = self.d.train.Net(shape)
        return {"shape": shape, **{k: v.numpy() for k, v in net.state_dict().items()}}

    def setUp(self):
        self.torch.manual_seed(12)
        self.root = Path(self.enterContext(tempfile.TemporaryDirectory()))
        (self.root / "bank").mkdir()
        self.file = self.root / "bank/0.npz"
        rng = self.np.random.default_rng(5)
        self.arrays = {
            "low": rng.integers(65536, size=(2, 2, 2, 28, 28), dtype="u2"),
            "hi": rng.integers(65536, size=(2, 2, 26, 26), dtype="u2"),
            "q": self.np.array([[0.50, 0.66], [1, 0.93]], "f4"),
            "pos": self.np.full((2, 2, 2, 2), 3.5, "f4"),
        }
        self.np.savez(self.file, **self.arrays)

    def test_registered_pairs_and_bad_banks(self):
        d, np = self.d, self.np
        data = d.Pairs(self.root, 5, "cpu")
        x, target, px, py, *_ = data.sample()
        self.assertEqual(tuple(x.shape), (10, 28, 28))
        self.assertEqual(tuple(px.shape), (10, 20))
        self.assertEqual(px.shape, py.shape)
        self.torch.testing.assert_close(target[::2], target[1::2], atol=0, rtol=0)
        for key, bad in (
            ("low", self.arrays["low"][:, :, 0]),
            ("hi", self.arrays["hi"].astype("u1")),
            ("pos", self.arrays["pos"] * np.nan),
            ("q", np.zeros((2, 2), "f4")),
        ):
            self.np.savez(self.file, **{**self.arrays, key: bad})
            for compact in (False, True):
                with self.assertRaises(ValueError):
                    d.Pairs(self.root, 1, "cpu", compact=compact)

    def test_compact_bank_keeps_all_codes_coordinates_and_sample_order(self):
        d, np, torch = self.d, self.np, self.torch
        count = 48
        self.arrays["low"] = np.arange(count * 2 * 28 * 28, dtype="u2").reshape(2, -1, 2, 28, 28)
        rng = np.random.default_rng(152)
        self.arrays["hi"] = rng.integers(65536, size=(2, count // 2, 26, 26), dtype="u2")
        self.arrays["pos"] = rng.uniform(2.0, 4.0, (2, count // 2, 2, 2)).astype("f4")
        np.savez(self.file, **self.arrays)
        full = d.Pairs(self.root, 7, "cpu")
        compact = d.Pairs(self.root, 7, "cpu", compact=True)
        self.assertLess(compact.frames.nbytes, full.frames.nbytes * 0.51)
        indices = torch.cat([torch.arange(count).flip(0), torch.tensor([0, 17, 17])])
        self.assertTrue(torch.equal(compact.rows(indices), full.rows(indices)))
        for seed in range(8):
            torch.manual_seed(seed)
            reference = full.sample()
            torch.manual_seed(seed)
            for x, y in zip(reference, compact.sample(), strict=True):
                self.assertTrue(torch.equal(x, y))

    def test_tensor_and_scalar_footprints_agree_at_unity_and_on_one_axis(self):
        torch, knots = self.torch, self.d.knots
        z = torch.ones(2, 4, 3, 3)
        for x, y in ((1.0, 1.0), (1.0, 0.37), (0.63, 0.75), (0.3, 0.4)):
            a = knots.taper(z, x, y)
            b = knots.taper(z, torch.tensor(x), torch.tensor(y))
            torch.testing.assert_close(a, b)
        self.assertEqual(knots.taper(z, 1.0, 1.0)[:, 0].sum().item(), 0.0)

    def test_large_centred_kernels_stay_neutral_after_integer_rounding(self):
        torch, qat = self.torch, self.d.qat
        # Eleven corrections, all with identical cost. Both polarities
        # should correct the first eleven eligible entries.
        w = torch.tensor([127.0, -116.0] + [-11 / 23] * 23).view(1, 5, 5)
        pair = torch.stack([w, -w]).requires_grad_()
        quantized = qat.kernel(pair, True)
        target = torch.tensor([127.0, -116.0] + [-1.0] * 11 + [0.0] * 12).view_as(w)
        torch.testing.assert_close(quantized, torch.stack([target, -target]))
        quantized.sum().backward()
        torch.testing.assert_close(pair.grad, torch.ones_like(pair))

    def test_symmetric_luma_and_zero_hidden_padding(self):
        torch, qat = self.torch, self.d.qat
        image = torch.arange(12).reshape(1, 1, 3, 4)
        expected = self.np.pad(image.numpy(), ((0, 0), (0, 0), (2, 2), (2, 2)), mode="symmetric")
        self.np.testing.assert_array_equal(qat.mirror(image, 2).numpy(), expected)
        net = self.d.train.Net("5x32,3x16,3x16,b4")
        src = torch.rand(3, 16, 17)
        src[0] = 0.75
        terms = torch.tensor([1.0, 0.75, 0.51, 0.0])
        spans = (0.49, 0.39, 0.36)
        with torch.no_grad():
            net.last.normal_(0, 0.12)
        a = qat.project(net, src, terms, spans, zero_hidden=True)
        b = qat.project(net, src, terms, spans)
        self.assertEqual(a.shape, (3, 4, 16, 17))
        self.assertEqual(a[0].abs().max(), 0)
        torch.testing.assert_close(a[:, :, 2:-2, 2:-2], b[:, :, 2:-2, 2:-2])
        self.assertGreater((a - b).abs().max(), 0)

    def test_phase_bank_and_local_structure(self):
        d, torch = self.d, self.torch
        for name, recipe in d.RECIPES.items():
            with self.subTest(recipe=name):
                mix = recipe.sources()
                self.assertAlmostEqual(sum(item[0] for item in mix.values()), 1.0)
                self.assertTrue(all(item[0] > 0 for item in mix.values()))
                self.assertEqual("reexpose" in mix, recipe.phase is not None)
        self.assertEqual(d.RECIPES["npu5-structure"].sources()["reexpose"], (0.24, 0.71, 0.81, 0.016))
        plane = torch.zeros(2, 20, 20)
        bars = plane.clone()
        bars[..., ::2] = 0.5
        for size in (4, 8):
            self.assertEqual(d.structure_error(plane, plane, size, 1.0).item(), 0)
            self.assertEqual(d.structure_error(bars, bars, size, 1.0).item(), 0)
            missed = d.structure_error(plane, bars, size, 1.0)
            opposite = d.structure_error(0.5 - bars, bars, size, 1.0)
            self.assertGreater(missed.item(), 0.9)
            self.assertGreater(opposite.item(), missed.item())

    def test_colour_follows_brightness_only_on_correlated_edges(self):
        t, knots = self.torch, self.d.knots
        area = t.zeros(2, 3, 5, 2, 3)
        correction = t.full((2, 2, 3), .03)
        self.assertEqual(t.count_nonzero(knots.colour_delta(area, correction)), 0)
        area[0, :, 1] = .4  # Neutral contrast
        area[1, 1, 1] = .4  # Green stroke
        delta = knots.colour_delta(area, correction)
        t.testing.assert_close(delta[0], t.zeros_like(delta[0]), atol=1e-7, rtol=0)
        self.assertTrue((delta[1, 1] > 0).all())
        self.assertTrue((delta[1, [0, 2]] < 0).all())
        y = t.einsum("bchw,c->bhw", delta, t.tensor([.2126, .7152, .0722]))
        t.testing.assert_close(y, t.zeros_like(y), atol=1e-7, rtol=0)
        self.assertLessEqual(knots.colour_delta(area, correction * 10).abs().max().item(), .041001)
        self.assertEqual(t.count_nonzero(knots.colour_delta(area, correction * 0)), 0)

    def test_rgb_reconstruction_and_neutral_gradients(self):
        t, knots = self.torch, self.d.knots
        y = t.rand(2, 8, 9, requires_grad=True)
        x, v = t.rand(2, 11) * 9 - .5, t.rand(2, 7) * 8 - .5
        correction = .03 * (t.rand(2, 7, 11) - .5)
        image = y[:, None].expand(-1, 3, -1, -1)
        # Compute the contrast gate independently in luma. In a grey
        # image the chromatic fit should make no further change.
        taps = knots._samples(image, x, v, None)[:, 0]
        energy = (taps[:, 1:] - taps[:, :1]).square().sum(1)
        u = ((energy / (energy + .002) + 6 * correction.abs() - .035) / .355).clamp(0, 1)
        amount = u * u * (3 - 2 * u)
        def smooth(x):
            z = x.clamp(0, 1)
            return z * z * (3 - 2 * z)

        dx = (2 * taps[:, 0] - (taps[:, 1] + taps[:, 2])).abs()
        dy = (2 * taps[:, 0] - (taps[:, 3] + taps[:, 4])).abs()
        turn = smooth(((dx + dy) * 127.5 - .25) / .15)
        stroke = smooth((255 * correction.abs() - 2.25) / 1.75)
        faint = 1 - smooth((energy / (energy + .002) - .002) / .012)
        gain = t.maximum(t.maximum(turn, stroke), faint)
        expected = knots._resolve(y, x, v, taps, correction * amount * gain, 1 - amount)
        full = knots.rgb(image, x, v, correction, area=.25)
        t.testing.assert_close(full, expected[:, None].expand_as(full))
        full.mean().backward()
        self.assertTrue(t.isfinite(y.grad).all())
        self.assertTrue((y.grad.abs() > 0).any())

    def test_straight_rgb_ramps_protect_strokes_and_orthogonal_colour_edges(self):
        t, knots = self.torch, self.d.knots
        # All three channels are locally affine. A one-level prediction
        # leaves a repeating pattern on a surface with no detail.
        x = t.arange(9, dtype=t.float32) - 4
        ramp = (.5 + (8 * x[:, None] + 4 * x[None, :]) / 255)[None, None]
        image = ramp.repeat(1, 3, 1, 1)
        u = t.tensor([[3., 3.25, 4.5, 5.75]])
        v = t.tensor([[3.125, 4.5, 5.625]])
        y = .5 + (8 * (v[:, :, None] - 4) + 4 * (u[:, None] - 4)) / 255
        taps = knots._samples(image, u, v, None)
        _, energy = knots._guide(taps)
        weak = t.ones_like(y) / 255
        zero = t.zeros_like(y)
        for area in [.25, .444, .7, .99]:
            got = knots.rgb(image, u, v, weak, area=area)
            t.testing.assert_close(got, y[:, None].expand_as(got))
        t.testing.assert_close(knots.ramp_gain(taps, weak, energy), zero)
        t.testing.assert_close(knots.ramp_gain(taps[:, :1], -weak, energy), zero)
        for sign in [-1, 1]:
            t.testing.assert_close(knots.ramp_gain(taps, 4 * sign * weak, energy), t.ones_like(y))
            t.testing.assert_close(knots.ramp_gain(taps, 3.125 * sign * weak, energy), zero + .5)
        # Red and blue have equal YCoCg weights. A luma-only curvature
        # test would erroneously suppress this edge.
        taps[:, 0, 1] += 2 / 255
        taps[:, 2, 1] -= 2 / 255
        t.testing.assert_close(knots.ramp_gain(taps, weak, energy), t.ones_like(y))

    def test_low_contrast_gate_preserves_zero_strength_and_strong_strokes(self):
        t, knots = self.torch, self.d.knots
        y = t.full((1, 7, 7), .5)
        # Inside a step the cubic term survives the neighbourhood
        # clamp. An isolated local maximum can clamp back to the centre.
        y[0, :, 3:] += .002
        x = t.tensor([[2.75]])
        rgb = y[:, None].expand(-1, 3, -1, -1)
        c = t.zeros(1, 1, 1)
        cubic = knots.base(y, x, x)
        linear = t.full((1, 3, 1, 1), .5 + .002 * .75)
        self.assertGreater(float(cubic.item()), float(linear[0, 0, 0, 0]))
        t.testing.assert_close(knots.rgb(rgb, x, x, c, area=.25, strength=0), cubic[:, None].expand_as(linear))
        t.testing.assert_close(knots.rgb(rgb, x, x, c + .001, area=.50), linear)
        # At the midpoint of the transition both the cubic boost and
        # the frozen correction contribute exactly half their value.
        native = (cubic[:, None] + .001).expand_as(linear)
        for area, expected in [(.72, .5 * (linear + native)), (.94, native), (.99, native)]:
            with self.subTest(area=area):
                t.testing.assert_close(knots.rgb(rgb, x, x, c + .001, area=area), expected)
        y[0, :, 3:] = .85
        expected = knots.base(y, x, x, c + .01)
        t.testing.assert_close(knots.rgb(rgb, x, x, c + .01, area=.25), expected[:, None].expand_as(linear))

    def test_extending_htp_preserves_the_start_and_changes_only_interior_scales(self):
        d, t = self.d, self.torch
        old = self.model(d.NPU5_SHAPE)
        new = d.extend_scale(old)
        with self.assertRaises(ValueError):
            d.extend_scale(new)
        with self.assertRaises(ValueError):
            d.train.Net("3x16,3x16,b4", scale_terms=6)
        a, b = d.load(old, "cpu"), d.load(new, "cpu")
        s = t.tensor([1., .625, .875, .3])
        t.testing.assert_close(a.kernels(s), b.kernels(s))
        self.assertFalse(hasattr(b, "rim"))
        with t.no_grad():
            b.last[4:, 0, 0] = t.tensor([1., 2.])
        for x, y, delta in [(0., 0., 0.), (.5, .5, 1.), (.625, .875, 1.5)]:
            s = t.tensor([1., x, y, 0.])
            diff = b.kernels(s)[1] - a.kernels(s)[1]
            self.assertAlmostEqual(float(diff[0, 0].detach()), delta, places=5)

    def test_outer_pairs_and_polynomial_scale(self):
        d, t = self.d, self.torch
        with self.assertRaises(ValueError):
            d.extend_gpu(self.model("4x32,1x8,b4"))
        old = self.model("4x48,1x16,1x16,b4")
        seed = d.extend_gpu(old)
        net = d.load(seed, "cpu")
        self.assertEqual(net.rim.shape, (6, 44, 4))
        self.assertEqual(t.count_nonzero(net.rim), 0)
        for weights in [net.last, *net.w]:
            self.assertEqual(t.count_nonzero(weights[4:]), 0)
        with t.no_grad():
            net.w[0].zero_()
            net.rim[0, 0] = t.tensor([1., 2., 4., 8.])
            net.last.zero_()
            net.last[4:, 0, 0] = t.tensor([1., 3.])
        for x, y in [(0., 0.), (.125, .375), (.5, .5), (.625, .875)]:
            weights, head = net.kernels(t.tensor([1., x, y, .5]))
            avg = (x + y) * .5
            self.assertAlmostEqual(float(head[0, 0].detach()), 4 * avg * (1 - avg) * (1 + 3 * (2 * avg - 1)))
            target = t.zeros(6, 6)
            target[1:5, 1:5] = -15 / 16
            target[2:4, 0] = .5
            target[2:4, -1] = 1
            target[0, 2:4] = 2
            target[-1, 2:4] = 4
            t.testing.assert_close(weights[0][0, 0], target)
            self.assertEqual(float(target.sum()), 0)

    def test_objectives_and_gradients(self):
        d = self.d
        htp = self.model("3x16,3x16,3x16,b4")
        gpu = self.model("4x32,1x8,b4")
        pairs = d.Pairs(self.root, 2, "cpu")
        large = d.initialize_htp(htp, 5)
        cases = [
            ("teacher", large, None, None),
            ("npu", d.initialize_htp(htp, 3), large, (0.49, 0.39, 0.36)),
            ("npu5", d.widen_luma(htp), large, (0.425, 0.296, 0.24)),
            ("npu5-display", d.widen_luma(htp), htp, d.NPU5_SPANS),
            ("npu5-structure", d.widen_luma(htp), htp, d.NPU5_SPANS),
            ("npu5-curve", d.extend_scale(d.widen_luma(htp)), htp, d.NPU5_SPANS),
            ("gpu", d.initialize_gpu(gpu), htp, None),
            ("gpu3", d.deepen_gpu(d.initialize_gpu(gpu)), htp, None),
            ("gpu-structure", d.extend_gpu(d.deepen_gpu(d.initialize_gpu(gpu))), d.widen_luma(htp), None),
        ]
        for kind, seed, target, spans in cases:
            with self.subTest(recipe=kind):
                net = d.load(seed, "cpu")
                teacher = d.load(target, "cpu") if target else None
                loss, scores = d.objective(net, teacher, pairs, d.RECIPES[kind], spans)
                loss.backward()
                self.assertTrue(self.torch.isfinite(scores).all())
                self.assertTrue(all(self.torch.isfinite(v.grad).all() for v in net.parameters()))
                self.assertGreater(net.last.grad.abs().sum().item(), 0)
                if teacher:
                    self.assertTrue(all(v.grad is None for v in teacher.parameters()))
        with self.assertRaises(ValueError):
            d.initialize_htp(gpu, 3)
        with self.assertRaises(ValueError):
            d.widen_luma(gpu)
        with self.assertRaises(ValueError):
            d.initialize_gpu(htp)
        with self.assertRaises(ValueError):
            d.deepen_gpu(gpu)


if __name__ == "__main__":
    unittest.main()
