"""Check the fit, data boundaries, and agreement between the probe and runtime."""

import copy
import hashlib
import importlib.util
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

try:
    import numpy as np
except ImportError:
    np = None

HERE = Path(__file__).resolve().parent
if np is not None:
    with patch.object(sys, "path", [str(HERE), *sys.path]):
        import kestrel_core as core
        import kestrel_probe as probe


@unittest.skipIf(np is None, "requires NumPy")
class KestrelTraining(unittest.TestCase):
    def test_profile(self):
        ref = probe.profile()
        self.assertEqual(core.v.r.pins(core.baseline()), ref["base"])
        self.assertEqual(set(ref["shaders"]), {"phase", "quad", "any", "show_any"})
        pairs = [probe.plan(i) for i in range(32)]
        for group in range(4):
            rows = pairs[8 * group : 8 * (group + 1)]
            self.assertEqual([p[0] for p in rows], list(range(8)))
            self.assertEqual(
                {p[1] for p in rows}, {(1.25, -0.5) if group % 2 == 0 else (-1.25, 0.5)}
            )
            self.assertEqual({p[2] for p in rows}, {group >= 2})
            self.assertEqual(
                [p[3] for p in rows],
                (["gpu", "worker"] if group < 2 else ["worker", "gpu"]) * 4,
            )
        for bad in (-1, 32, False, 1.0):
            with self.assertRaises(ValueError):
                probe.plan(bad)
        rows = ref["records"]
        self.assertEqual(len({r["digest"] for r in rows}), 32)
        self.assertEqual(len({r["inputs"]["input"] for r in rows}), 32)
        self.assertEqual({r["phase"] for r in rows}, {"0" * 25})
        for key, shape in (("left", (20, 6)), ("right", (6, 24))):
            w = np.asarray(ref["fit"][key])
            self.assertEqual(w.shape, shape)
            self.assertTrue(np.isfinite(w).all())

    def test_training_split(self):
        pool = probe.finch.sk.tile_order()[210:420].ravel()
        other = probe.finch.sk.tile_order()[420:].ravel()
        with patch.object(
            probe.finch, "tiles", return_value=pool[:768].reshape(4, 192)
        ):
            selected = probe.training_tiles(None)
        np.testing.assert_array_equal(selected[:4].ravel(), pool[:768])
        key = probe.order_digest(selected)
        self.assertEqual(
            key, hashlib.sha256(selected.astype("<i4").tobytes()).hexdigest()
        )
        self.assertNotEqual(key, probe.order_digest(selected[::-1]))
        for bad in [selected[0, 0], other[0]]:
            copy_ids = selected.copy()
            copy_ids[4, 2] = bad
            with self.assertRaises(ValueError):
                probe.order_digest(copy_ids)
        ref = probe.profile()
        meta = {
            "tiles": selected.tolist(),
            **{k: copy.deepcopy(ref[k]) for k in ("worker", "probe", "records")},
        }
        with patch.object(probe, "profile", return_value={**ref, "order": key}):
            self.assertTrue(all(probe.validate(meta).values()))
            meta["probe"] = "a" * 64
            self.assertEqual(probe.validate(meta), {"probe": False, "worker": True})
            meta["records"][5]["picture"] = "b" * 64
            with self.assertRaisesRegex(ValueError, "observations"):
                probe.validate(meta)
            meta["records"].pop()
            with self.assertRaisesRegex(ValueError, "incomplete"):
                probe.validate(meta)

    @unittest.skipUnless(importlib.util.find_spec("torch"), "requires PyTorch")
    def test_projections(self):
        with patch.object(sys, "path", [str(HERE), *sys.path]):
            import kestrel_fit as fit
        # A homogeneous input has zero left projection regardless of the
        # learned context, including a nonzero gate and noncentral phase.
        raw = np.zeros((1, 12, 16, 16, 44), "f2")
        raw[..., :4] = [0.75, 0.5, 0.125, 1.0]
        raw[..., 4:16] = 0.5
        raw[..., 24:32] = 1
        raw[..., 32:40] = 0.75
        raw[..., 40:44] = [-1.25, 0.50, 0.75, 0.125]
        d = {
            "raw": raw,
            "out": np.full(raw.shape[:-1], 127, "f4"),
            "target": np.full(raw.shape[:-1], 126, "u1"),
        }
        a = fit.features(d, "cpu").float()
        self.assertEqual(a.shape, (1, 12, 16, 16, 49))
        self.assertEqual(a[..., :20].count_nonzero(), 0)
        np.testing.assert_array_equal(
            a[0, 0, 0, 0, 40:].numpy(),
            [-1.25, 0.5, 0.25, 0.125, 0.75, 0.5, 126, 127, 1.0],
        )
        ref = probe.profile()["fit"]
        torch = fit.t
        left = torch.tensor(ref["left"])
        right = torch.tensor(ref["right"]).T
        predicted = (a[..., :20] @ left) * (a[..., 20:44] @ right).relu()
        self.assertEqual(predicted.count_nonzero(), 0)
        # Even if total fine energy and image error stay fixed, a pattern
        # unrelated to the reference should get a higher residual score.
        y = torch.zeros((2, 1, 12, 16, 16))
        y[..., 5, 5] = 10.0
        e = y.clone()
        e[1] = e[1].roll(5, -1)
        dx = fit.adj([0.0, 0.0], "cpu")
        metrics, contrast = fit.calc(e, y, dx, dx)
        self.assertTrue(torch.equal(metrics[0, :4], metrics[1, :4]))
        self.assertEqual(contrast.tolist(), [1.0, 0.0])
        self.assertGreater(metrics[1, 4], metrics[0, 4])
        self.assertGreater(metrics[1, 5], metrics[0, 5])
        raw[..., 12] = 0.625
        a = fit.features(d, "cpu").float()
        self.assertEqual(float(a[0, 0, 0, 0, 8]), 31.875)
        self.assertEqual(a[..., :20].count_nonzero(), 12 * 16 * 16)
        with tempfile.TemporaryDirectory() as folder, patch.object(probe, "TILES", 1):
            folder = Path(folder)
            path = folder / "00.npz"
            np.savez(path, **d)
            meta = {"digest": probe.digest(d)}
            self.assertEqual(probe.digest(fit.load(folder, 0, meta)), meta["digest"])
            d["target"][0, 0, 0, 0] += 1
            np.savez(path, **d)
            with self.assertRaisesRegex(ValueError, "capture"):
                fit.load(folder, 0, meta)
            np.savez(path, **{**d, "out": d["out"].astype("f2")})
            with self.assertRaisesRegex(ValueError, "shape or dtype"):
                fit.load(folder, 0, meta)


if __name__ == "__main__":
    unittest.main()
