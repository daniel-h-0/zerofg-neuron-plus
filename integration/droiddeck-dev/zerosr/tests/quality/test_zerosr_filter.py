"""CPU and serialized contracts for ZeroSR's learned temporal filter."""

import importlib.util
import sys
import unittest
from itertools import product
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

try:
    import numpy as np
except ImportError:
    np = None

ROOT = Path(__file__).resolve().parents[2]
BENCH = ROOT / "temporal_bench"


def load(stem):
    spec = importlib.util.spec_from_file_location(stem, BENCH / (stem + ".py"))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


@unittest.skipUnless(np is not None, "needs NumPy")
class Export(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.export = load("trajectory_export")

    def test_shipped_coefficients_and_feature_order(self):
        text = self.export.HEADER.read_text()
        model = self.export.read(text)
        self.assertEqual(model["mix.0.weight"].shape, (12, 24))
        self.assertEqual(sum(v.size for v in model.values()), 404)
        self.assertEqual(text, self.export.glsl(model))
        with self.assertRaises(ValueError):
            self.export.read(text.replace(" * a.y;", " * a.z;", 1))
        with self.assertRaises(ValueError):
            self.export.read(text.replace(" * h4.x;", " * h0.x;", 1))

    def test_roundtrip_and_malformed_weights(self):
        for h, width, out in product((4, 8, 12), (16, 20, 24), (4, 8)):
            rng = np.random.default_rng(h)
            shapes = ((h, width), (h,), (out, h), (out,))
            net = {k: rng.normal(size=s).astype("f4") for k, s in zip(self.export.KEYS, shapes)}
            decoded = self.export.read(self.export.glsl(net))
            for k, value in net.items():
                np.testing.assert_array_equal(decoded[k], value)
            for bad in (np.full(h, np.nan, "f4"), np.zeros(h), np.zeros(h + 1, "f4")):
                with self.assertRaises(ValueError):
                    self.export.glsl({**net, "mix.0.bias": bad})


@unittest.skipUnless(np is not None and importlib.util.find_spec("torch"), "needs PyTorch")
class Temporal(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        import torch

        with patch.object(sys, "path", [str(BENCH), *sys.path]), patch.dict(sys.modules):
            cls.fit = load("trajectory_fit")
            export = load("trajectory_export")
        cls.t = torch
        weights = export.read(export.HEADER.read_text())
        cls.net = cls.fit.Temporal(*weights["mix.0.weight"].shape, len(weights["mix.2.bias"]))
        cls.net.load_state_dict(
            {k: cls.t.from_numpy(v.copy()) for k, v in weights.items()}
        )

    def sample(self):
        t = self.t
        x = t.zeros(2, 24, 8, 8)
        x[:, 0] = 0.46
        x[:, 3] = 0.02
        x[:, 4] = 0.04
        x[:, 5] = -0.01
        x[:, 6:8] = 0.25
        x[:, 8] = 0.3
        x[:, 9] = 0.6
        x[:, 10] = 0.03
        x[:, 11] = 1.0
        x[:, 18] = 0.444
        prev = t.zeros_like(x[:, :4])
        prev[:, 0] = 0.55
        prev[:, 3] = 0.025
        return x, prev

    def test_expand_four_output_checkpoint(self):
        t = self.t
        old = self.fit.Temporal(12)
        new = self.fit.Temporal(12, outputs=8)
        new.initialize({k: v.numpy() for k, v in old.state_dict().items()})
        for a, b in zip(old.parameters(), new.parameters()):
            t.testing.assert_close(a, b[:len(a)])
            self.assertEqual(t.count_nonzero(b[len(a):]), 0)

    def test_display_gains_do_not_recur(self):
        t = self.t
        x, prev = self.sample()
        x[:, 12] = 0.5
        net = self.fit.Temporal(12, outputs=8)
        net.load_state_dict(self.net.state_dict())
        with t.no_grad():
            net.mix[2].weight[4:7] = 0
            net.mix[2].bias[4:7] = -5
            keep, display = net.step(x, prev)
            net.mix[2].bias[4:7] = 6
            other, shown = net.step(x, prev)
            t.testing.assert_close(keep, other)
            self.assertGreater(float((shown - display).abs().max()), 0.001)

    def test_invalid_history_is_a_spatial_prediction(self):
        x, prev = self.sample()
        # An overlay or the first observation after a cut has no history.
        x[0, 11] = 0
        x[1, 11] = round(0.73 * 255 / 16) / 255
        keep, y = self.net.step(x, prev)
        # The two spatial gains can still adapt to the current image.
        self.t.testing.assert_close(y, keep[:, 0])
        self.assertTrue((y > 0.44).all() and (y < 0.50).all())
        other, shown = self.net.step(x, -prev)
        self.t.testing.assert_close(other, keep)
        self.t.testing.assert_close(shown, y)

    def test_motion_features_and_unsupported_history(self):
        t = self.t
        net = self.fit.Temporal(8, 24)
        x, prev = self.sample()
        x[:, 20:24] = x.new_tensor([0.10, 0.03, 0.30, 0.005])[None, :, None, None]
        features = []
        handle = net.mix.register_forward_pre_hook(lambda _, args: features.append(args[0]))
        net.step(x, prev)
        x[:, 11] = 0
        net.step(x, prev)
        net.step(x, -prev)
        handle.remove()
        present, absent, other = features
        self.assertTrue(t.all(present[..., 20:] > 0))
        self.assertTrue(t.all(absent[..., 20:] == 0))
        t.testing.assert_close(absent, other)
        t.testing.assert_close(absent[..., 16:20], x[:, 20:24].permute(0, 2, 3, 1) / 0.345)

    def test_support_can_be_revoked_by_colour(self):
        x, prev = self.sample()
        _, blended = self.net.step(x, prev)
        self.assertGreater(float(blended.detach().mean()), 0.48)
        prev[:, 1] = 0.49
        keep, blocked = self.net.step(x, prev)
        _, rejected = self.net.step(x, -prev)
        self.t.testing.assert_close(blocked, rejected)
        self.assertGreater(float((blended - blocked).abs().detach().mean()), 0.005)
        self.t.testing.assert_close(keep[:, 1], x[:, 1])

    def test_reference_is_only_a_target_and_the_loss_has_gradients(self):
        t = self.t
        x, _ = self.sample()
        seq = x.permute(0, 2, 3, 1)[:, None].repeat(1, 5, 1, 1, 1)
        scale = (t.arange(8) + 0.5) / 4 - 1
        grid = t.stack(t.meshgrid(scale, scale, indexing="xy"), -1)
        noise = t.full((2, 5, 1, 8, 8), 0.5)
        clean = self.net(seq, grid, noise)
        seq[..., 16:18] = -4
        seq[..., 19] = (grid[..., 0] > 0).float()
        t.testing.assert_close(self.net(seq, grid, noise), clean)
        seq[..., 12] = 0.5
        value, metrics = self.fit.loss(
            self.net, seq, grid, noise,
            SimpleNamespace(motion=2.18, high=0.55, detail=1.33, change=0.18, relative=0.75, excess=0.40)
        )
        self.assertTrue(t.isfinite(metrics).all())
        value.backward()
        for p in self.net.parameters():
            self.assertTrue(t.isfinite(p.grad).all())
            self.assertTrue(p.grad.abs().max() > 0)


if __name__ == "__main__":
    unittest.main()
