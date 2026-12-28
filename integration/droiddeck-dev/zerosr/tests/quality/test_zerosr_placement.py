"""Checks for the learned placement of stationary four-phase samples."""

import importlib.util
import itertools
import sys
import unittest
from pathlib import Path
from unittest.mock import patch

try:
    import numpy as np
except ImportError:
    np = None

BENCH = Path(__file__).resolve().parents[2] / "temporal_bench"


def load(name):
    spec = importlib.util.spec_from_file_location(name, BENCH / (name + ".py"))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


@unittest.skipUnless(np is not None, "needs NumPy")
class Export(unittest.TestCase):
    def test_exact_roundtrip_and_expression(self):
        export = load("placement_export")
        text = export.HEADER.read_text()
        weights = export.read(text)
        self.assertEqual(sum(v.size for v in weights.values()), 51)
        self.assertEqual(text, export.glsl(weights))
        for changed in (
            text.replace("dot(x,", "dot(y,", 1),
            text.replace("2.25", "1.25"),
            text.splitlines()[0],
        ):
            with self.assertRaises(ValueError):
                export.read(changed)
        for v in (np.ones(4), np.ones(3, "f4"), np.full(4, np.inf, "f4")):
            with self.assertRaises(ValueError):
                export.glsl(dict(weights, **{"head.bias": v}))


@unittest.skipUnless(
    np is not None and importlib.util.find_spec("torch"), "needs Torch"
)
class Stationary(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        import torch

        cls.t = torch
        with patch.object(sys, "path", [str(BENCH)] + sys.path):
            cls.fit = load("placement_fit")
            cls.data = load("placement_data")
        export = load("placement_export")
        w = export.read(export.HEADER.read_text())
        cls.net = cls.fit.Placement()
        cls.net.load_state_dict({k: torch.from_numpy(v) for k, v in w.items()})

    def test_equal_weights_and_sharp_limit_are_independent_of_order(self):
        t = self.t
        linear = t.tensor([4.0, 8.0, -3.0, -9.0])
        placed = t.tensor([2.0, 12.0, 1.0, -10.0])
        weight = t.tensor([4.0, 1.0, 2.0, 1.0])
        values = t.stack([linear, placed, weight])
        x = t.stack([values[:, i].flatten() for i in itertools.permutations(range(4))])
        x = t.cat([x, t.full((len(x), 1), 0.25)], -1)
        features, basis = self.fit.features(x)
        self.assertEqual(features.shape, (24, 8))
        t.testing.assert_close(features, features[:1].expand_as(features))
        t.testing.assert_close(basis, basis[:1].expand_as(basis))
        goal = (placed @ weight) / weight.sum() - linear.mean()
        t.testing.assert_close(basis.sum(-1), goal.expand(len(x)))
        fitted = self.net(features)
        actual = self.fit.guarded(x, fitted)
        t.testing.assert_close(actual, actual[:1].expand_as(actual))
        self.assertTrue(((actual >= -0.5) & (actual <= 2.25)).all())

    def test_flat_brightness_cannot_print_the_lattice(self):
        t = self.t
        # Even if one phase is favoured, return the same mean everywhere.
        x = t.zeros(4, 13)
        x[:, :4] = x[:, 4:8] = t.tensor([11.0, -9.0, 5.0, -7.0])
        x[:, 8:12] = t.eye(4) + 0.05
        x[:, 12] = t.tensor([0.25, 4 / 9, 0.64, 0.99])
        features, basis = self.fit.features(x)
        self.assertGreater(basis.sum(-1).abs().min(), 3)
        gains = self.fit.guarded(x, self.net(features))
        t.testing.assert_close(gains, t.zeros_like(gains))
        x[:, 4:8] += 13
        # With strong spatial evidence and a zero model only the area
        # safeguard can restore placement near 1:1.
        g = self.fit.guarded(x, t.zeros_like(gains))
        expected = t.tensor([0.0, 0.0, 0.375, 0.75])
        t.testing.assert_close(g, expected[:, None].expand_as(g))

    def test_registration_and_objective(self):
        t, data = self.t, self.data
        phase = np.array([119, 139, 132, 122], "u1")
        raw = np.broadcast_to(phase[:, None, None, None], (4, 36, 40, 3)).copy()
        truth = np.full((72, 80, 3), 128, "u1")

        def sample():
            return data.patches(11, raw, raw, truth, count=3, device="cpu")

        patches = sample()
        self.assertTrue(t.equal(patches, sample()))
        self.assertEqual(patches.shape, (7, 3, data.P, data.P, 15))
        batch = patches.flatten(0, 1).float()
        self.assertTrue(t.isfinite(batch).all())
        t.testing.assert_close(batch[..., 12], t.full_like(batch[..., 12], 0.25))
        t.testing.assert_close(batch[:6, ..., :4], batch[:6, ..., 4:8])
        t.testing.assert_close(batch[:6, ..., 13], t.zeros_like(batch[:6, ..., 13]))
        self.assertLess((batch[..., 8:12].sum(-1) - 1.0).abs().max(), 0.001)
        loss = self.fit.objective(self.net, batch)
        loss.backward()
        self.assertTrue(t.isfinite(loss))
        self.assertTrue(all(t.isfinite(p.grad).all() for p in self.net.parameters()))
        for bad in (raw[:3], raw[:, :, :8]):
            with self.assertRaises(ValueError):
                data.patches(11, bad, raw, truth, device="cpu")


if __name__ == "__main__":
    unittest.main()
