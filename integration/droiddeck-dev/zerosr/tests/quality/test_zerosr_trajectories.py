"""Phase, crop and parameter contracts for continuous ZeroSR history fitting."""

import importlib.util
import re
import sys
import tempfile
import unittest
from collections import Counter
from pathlib import Path
from unittest.mock import patch

try:
    import numpy as np
except ImportError:
    np = None

ROOT = Path(__file__).resolve().parents[2]
BENCH = ROOT / "temporal_bench"


def load(path):
    spec = importlib.util.spec_from_file_location(path.stem, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


@unittest.skipUnless(np is not None, "needs NumPy")
class Trajectories(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        # Import once outside patch.dict. Unloading the native extension
        # after the first test makes subsequent Torch imports fail.
        if importlib.util.find_spec("torch"):
            import torch  # noqa: F401

        with patch.object(sys, "path", [str(BENCH), *sys.path]):
            cls.tr = load(BENCH / "trajectories.py")
        cls.htp = load(ROOT / "spatial/htp.py")

    def labels(self):
        k = np.arange(self.tr.FRAMES)
        x = [-1, 3, -3, 1]
        y = [-3, -1, 1, 3]
        return np.column_stack((k, k % 4, np.array([x, y], float).T[k % 4] / 8))

    def test_mixed_overlay_covers_samplers_and_low_contrast_frame_rates(self):
        expected = {"fixed", "shifted", "blink", "hidden"}
        groups = {}
        for i in range(self.tr.CLIPS):
            hud = self.tr.mixed_hud(i)
            groups.setdefault(self.tr.sampling(i), set()).add(hud)
            if i >= 180:
                groups.setdefault(self.tr.scenario(i)[-1], set()).add(hud)
        self.assertEqual(len(groups), 9)
        for key, sample in groups.items():
            self.assertEqual(sample, expected, key)
        self.assertEqual(Counter(map(self.tr.mixed_hud, range(self.tr.CLIPS))),
                         dict(fixed=96, blink=48, shifted=48, hidden=48))

    def test_coverage_requires_twice_the_offset(self):
        a = self.labels()
        np.testing.assert_equal(self.tr.offsets(a), a[:, 2:])
        np.testing.assert_equal(self.tr.offsets(a * [1, 1, 2, 2], 2), a[:, 2:])
        for labels, factor in [(a, 2), (a[::-1], 1), (a[:-1], 1), (a * [1, 1, -1, 1], 1)]:
            with self.assertRaises(ValueError):
                self.tr.offsets(labels, factor)

    def test_premultiplied_screen_never_adds_invisible_world_colour(self):
        pixel = np.array([[253, 240, 9, 255]] * 3, "u1")
        ui = np.array([[0, 0, 0, 0], [65, 0, 6, 128], [240, 30, 215, 255]], "u1")
        expected = [[253, 240, 9, 255], [191, 120, 10, 255], [240, 30, 215, 255]]
        np.testing.assert_array_equal(self.tr.composite(pixel, ui), expected)
        with self.assertRaises(ValueError):
            self.tr.composite(pixel, ui[:1])

    @unittest.skipUnless(importlib.util.find_spec("cv2"), "needs OpenCV")
    def test_controlled_ui_is_composited_after_camera_sampling(self):
        world = np.full((4, 36, 64, 4), 95, "u1")
        world[..., 3] = 255
        world[:, :, 1::3, 0] = 35
        target = world.copy()
        target[:, 12:16, 20:26] = [228, 19, 111, 255]
        alpha = np.zeros(world.shape[:-1], "u1")
        alpha[:, 12:16, 20:26] = 255
        screen = np.zeros((4, 18, 32, 4), "u1")
        screen[:, 6:8, 10:13] = [228, 19, 111, 255]
        for method in ("cubic", "lanczos"):
            for sigma, gain in [(0, 1.), (.67, .37)]:
                gt = target.copy()
                def compose(ui):
                    return np.stack(list(self.tr.resampled(gt, world, ui, alpha, self.labels()[:4],
                                                           method, sigma, gain)))
                fixed = compose(screen)
                np.testing.assert_equal(fixed[:, 6, 10], np.broadcast_to(gt[0, 12, 20], (4, 4)))
                self.assertGreater(np.ptp(fixed[:, 2, 2, 0]), 0)
                moved = screen.copy()
                moved[1] = np.roll(moved[1], 1, 1)
                moved[2] = 0
                displaced = compose(moved)
                self.assertTrue(np.all(displaced[1:3, 6, 10, 1] == 95))
                np.testing.assert_equal(displaced[[0, 3]], fixed[[0, 3]])

    def test_unlock_and_a_phase_slip_do_not_teach_history(self):
        labels = self.labels()
        rows = [f"{int(f)} {int(p)} 0 1 1200 2 2 0" for f, p, _, _ in labels]
        rows[0] = "0 0 0 0 1200"
        rows[1] = "1 1 0 1 1200 1 3 0"
        rows[2] = "2 2 0 1 1200 1 1 0"
        rows[20] = "20 0 0 1 1200 1 2 0"
        valid = self.tr.motion("\n".join(rows), labels)
        self.assertEqual(np.flatnonzero(~valid).tolist(), [0, 2, 20])
        for bad in (rows[1:], rows[::-1], [*rows[:-1], rows[0]], [*rows[:-1], rows[-1] + " extra"]):
            with self.assertRaises(ValueError):
                self.tr.motion("\n".join(bad), labels)

    def test_extend_only_an_unqualified_prefix_and_never_change_it(self):
        tr = self.tr
        def packet(valid):
            data = {k: np.arange(len(valid)) for k in ("offset", "rgb", "gt", "ids", "instances", "coverage", "truth")}
            return dict(data, valid=np.asarray(valid))
        base = packet([False] * 7 + [True] * 9 + [False] * 7 + [True] * 5)
        self.assertEqual(len(base["valid"]), tr.FRAMES)
        longer = packet([*base["valid"], *([True] * 24)])
        self.assertFalse(tr.has_window(base["valid"]))
        self.assertTrue(tr.has_window(longer["valid"]))
        for original, tail, count, selected in ((base, 0, 1, base), (base, 24, 2, longer),
                                                (longer, 24, 1, longer)):
            with patch.object(tr, "record", side_effect=[original, longer]) as record:
                with tr.qualified_record(68, "replay", "render", "blink", tail) as data:
                    self.assertIs(data, selected)
                self.assertEqual(record.call_count, count)
        for field in base:
            changed = packet(longer["valid"].copy())
            changed[field][0] = 1
            with patch.object(tr, "record", side_effect=[base, changed]):
                with self.assertRaisesRegex(ValueError, "extension changed " + field):
                    with tr.qualified_record(68, "replay", "render", "blink", 24):
                        self.fail("accepted a different prefix")
        with patch.object(tr, "record", side_effect=[base, packet([*base["valid"], False])]):
            with self.assertRaisesRegex(ValueError, "no clean"):
                with tr.qualified_record(68, "replay", "render", "blink", 1):
                    self.fail("accepted a phase slip")

    def test_sampling_and_holdouts(self):
        train = [self.tr.scenario(i) for i in range(self.tr.CLIPS)]
        self.assertEqual(len(train), 240)
        self.assertEqual(
            Counter(t[0] for t in train), {"mix": 113, "scrub": 73, "town": 27, "forest": 27}
        )
        self.assertEqual({t[2] for t in train}, {70000 + 53 * i for i in range(240)})
        self.assertTrue(any(t[3] == t[5] and t[4] > t[6] for t in train))
        self.assertTrue(any(t[4] == t[6] and t[3] > t[5] for t in train))
        self.assertTrue(all(0 < t[5] <= t[3] and 0 < t[6] <= t[4] for t in train))
        self.assertEqual(
            Counter(self.tr.sampling(i) for i in range(240)),
            {"direct": 121, "coverage": 39, "lanczos": 46, "cubic": 34},
        )

    def test_htp_header_reverses_kernel_order_and_preserves_the_last_layer(self):
        a = self.htp.read(ROOT / "npu_sr/knot_weights.h")
        self.assertEqual(a["shape"], "5x32,3x16,3x16,b4")
        self.assertEqual(a["shape"], self.htp.NPU5_SHAPE)
        self.assertEqual(a["last"].shape, (6, 4, 16))
        self.assertTrue(np.any(a["last"][4:]))
        model = (ROOT / "npu_sr/knot_model.h").read_text()
        spans = re.search(r"spans\[KNOT_DEPTH\] = \{([^}]+)\}", model)[1]
        self.assertEqual(tuple(float(t.strip().removesuffix("f")) for t in spans.split(",")), self.htp.NPU5_SPANS)
        self.assertGreater(np.std(a["last"]), 0)
        self.assertFalse(np.any(a["last"][0, 0]))
        # Fill every kernel with independent values so a matching pair of
        # dimensions cannot conceal a transposed channel or filter index.
        rng = np.random.default_rng(7)
        for k in ("w.0", "w.1", "w.2", "slope.1"):
            a[k] = rng.normal(size=a[k].shape).astype("f4")
        text = self.htp.header(a)
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp) / "weights.h"
            p.write_text(text)
            b = self.htp.read(p)
            for k, v in a.items():
                if k == "w.0":
                    v = v.astype("f8")
                    v = (v - v.mean((2, 3, 4), keepdims=True)).astype("f4")
                    # The first layer is centered in float64 and printed
                    # with nine significant digits before float32 packing.
                    np.testing.assert_array_max_ulp(v, b[k], maxulp=1)
                else:
                    np.testing.assert_equal(v, b[k])
            p.write_text(text.replace("kSlope0[32]", "kSlope0[33]"))
            with self.assertRaises(ValueError):
                self.htp.read(p)
            for key in ("kKnotW0", "kKnotHead"):
                p.write_text(text.replace(key + "[6]", key + "[4]"))
                with self.assertRaises(ValueError):
                    self.htp.read(p)
            with self.assertRaises(ValueError):
                self.htp.header({**a, "last": a["last"][:5]})

    def test_htp_luma_can_widen_without_widening_the_two_hidden_convolutions(self):
        rng = np.random.default_rng(921)
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp) / "weights.h"
            for side in (3, 5, 7):
                model = {"shape": f"{side}x32,3x16,3x16,b4", "last": np.zeros((4, 4, 16))}
                for i, (k, inputs, outputs) in enumerate(((side, 1, 32), (3, 32, 16), (3, 16, 16))):
                    model[f"w.{i}"] = rng.normal(size=(4, outputs, inputs, k, k)).astype("f4")
                    model[f"slope.{i}"] = rng.normal(size=outputs).astype("f4")
                text = self.htp.header(model)
                self.assertIn(f"kKnotW0[4][{side * side}][32]", text)
                self.assertIn("kKnotW1[4][288][16]", text)
                self.assertIn("kKnotW2[4][144][16]", text)
                p.write_text(text)
                result = self.htp.read(p)
                first = model["w.0"].astype("f8")
                model["w.0"] = (first - first.mean((2, 3, 4), keepdims=True)).astype("f4")
                for key, value in model.items():
                    if key == "w.0":
                        # DC subtraction takes place in double precision,
                        # followed by decimal export and a float32 load.
                        np.testing.assert_array_max_ulp(result[key], value, maxulp=1)
                    else:
                        np.testing.assert_equal(result[key], value)
            for bad in ("7x32,3x32,3x16,b4", "7x32,3x16,3x17,b4", "7x32,3x16,b4"):
                with self.assertRaisesRegex(ValueError, "Unsupported HTP shape"):
                    self.htp.header({**model, "shape": bad})
            p.write_text(text.replace("KNOT_FIRST = 32", "KNOT_FIRST = 16"))
            with self.assertRaises(ValueError):
                self.htp.read(p)

    @unittest.skipUnless(importlib.util.find_spec("torch"), "needs training dependencies")
    def test_only_out_of_crop_reference_flow_can_saturate(self):
        import torch

        with patch.object(sys, "path", [str(BENCH), str(ROOT / "spatial"), *sys.path]), patch.dict(sys.modules):
            module = load(BENCH / "trajectory_features.py")
            fit = load(BENCH / "trajectory_fit.py")
        values = torch.zeros(2, 24)
        values[0, 16:18] = torch.tensor([65504 + 96, -65504 - 48])
        values[1, 16:18] = torch.tensor([2.25, -0.125])
        packed = module.pack(values, 22)
        self.assertEqual(packed.dtype, torch.float16)
        self.assertEqual(packed[:, 16:18].tolist(), [[module.P, -module.P], [2.25, -0.125]])
        for channel, error in [(16, torch.inf), (17, torch.nan), (14, 65600), (19, torch.nan)]:
            invalid = values.clone()
            invalid[0, channel] = error
            with self.assertRaisesRegex(ValueError, "invalid"):
                module.pack(invalid, 22)
        with tempfile.TemporaryDirectory() as directory:
            shape = (256, module.L, module.P, module.P, 24)
            data = np.lib.format.open_memmap(Path(directory) / "000.npy", mode="w+", dtype="f2", shape=shape)
            data[-1, -1, -1, -1, 17] = np.inf
            del data
            with self.assertRaisesRegex(ValueError, "nonfinite trajectories"):
                fit.dataset(Path(directory), 1, "cpu")

    @unittest.skipUnless(importlib.util.find_spec("torch"), "needs training dependencies")
    def test_visibility_rejects_cuts_reveals_and_siblings_and_normalizes_taps(self):
        import torch
        with patch.object(sys, "path", [str(BENCH), str(ROOT / "spatial"), *sys.path]), patch.dict(sys.modules):
            features = load(BENCH / "trajectory_features.py")
            fit = load(BENCH / "trajectory_fit.py")
        cls = torch.ones(2, 4, 5, dtype=torch.long)
        ids = torch.full_like(cls, 73)
        alpha = torch.zeros_like(ids)
        flow = torch.full((1, 1, 4, 5, 2), .25)
        y, x = torch.meshgrid(torch.arange(4), torch.arange(5), indexing="ij")
        def admit(t=1):
            return features.donor_mask(cls, ids, alpha, torch.tensor(t), x, y, flow)
        self.assertFalse(admit(0).any())
        self.assertEqual(admit()[0, 0, 1, 1], 15)
        self.assertEqual(admit()[0, 0, -1, -1], 1)
        ids[0, 1, 2] = 74
        self.assertEqual(admit()[0, 0, 1, 1], 13)
        self.assertEqual(admit()[0, 0, 1, 2], 0)
        alpha[0, 2, 1] = 110
        self.assertEqual(admit()[0, 0, 1, 1], 9)
        prev = torch.full((1, 1, 4, 5), 100.)
        prev[0, 0, 1, 1], prev[0, 0, 2, 2] = 3., 13.
        old, ok = fit.visible_sample(prev, flow, admit())
        self.assertTrue(ok[0, 0, 1, 1])
        self.assertFalse(ok[0, 0, 1, 2])
        self.assertAlmostEqual(float(old[0, 0, 1, 1]), 4.)
        cls[0, 1, 1] = 2
        self.assertEqual(admit()[0, 0, 1, 1], 0)
        flow[0, 0, 1, 1, 0] = -10
        self.assertEqual(admit()[0, 0, 1, 1], 0)

    @unittest.skipUnless(importlib.util.find_spec("torch"), "needs training dependencies")
    def test_reference_motion_visibility_and_target_cannot_steer_the_controller(self):
        import torch
        with patch.object(sys, "path", [str(BENCH), str(ROOT / "spatial"), *sys.path]), patch.dict(sys.modules):
            fit = load(BENCH / "trajectory_fit.py")
        model = fit.Temporal(12, 24, 8)
        rng = torch.Generator().manual_seed(8848)
        x = torch.rand(3, 30, 5, 5, generator=rng)
        history = torch.rand(3, 4, 5, 5, generator=rng)
        expected = model.step(x, history)
        x[:, [14, 15, 16, 17, 19, 29]] = 67.
        for got, ref in zip(model.step(x, history), expected):
            torch.testing.assert_close(got, ref, atol=0, rtol=0)
        x[:, 9] = x[:, 8] + .2
        for got, ref in zip(model.step(x, history), model.step(x[:, :24], history)):
            # The new colour adjustment changes the display only. With full
            # detail, the history must still exactly match the earlier fit.
            if got.ndim == 4:
                torch.testing.assert_close(got, ref, atol=0, rtol=0)

    @unittest.skipUnless(importlib.util.find_spec("torch"), "needs training dependencies")
    def test_crops_follow_motion_and_cannot_cross_a_bad_label(self):
        with patch.object(sys, "path", [str(BENCH), str(ROOT / "spatial"), *sys.path]), patch.dict(sys.modules):
            features = load(BENCH / "trajectory_features.py")
        ids = np.ones((28, 72, 128), dtype="u1")
        valid = np.ones(len(ids), bool)
        valid[[0, 13, 26]] = False
        truth = np.zeros((*ids.shape, 2), dtype="f2")
        truth[..., 0] = -2
        raw = {"ids": ids, "valid": valid, "truth": truth}
        positions = features.centres(raw, 467)
        self.assertEqual(positions.shape, (384, 12, 3))
        self.assertTrue(valid[positions[..., 0]].all())
        np.testing.assert_equal(np.diff(positions[..., 0]), np.ones((384, 11)))
        x = positions[..., 1]
        np.testing.assert_equal(x[:, :-1], np.maximum(8, x[:, 1:] - 2))
        valid[::4] = False
        with self.assertRaises(ValueError):
            features.centres(raw, 467)


if __name__ == "__main__":
    unittest.main()
