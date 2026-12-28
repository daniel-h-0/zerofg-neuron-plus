"""Run here with Python 3.11+, NumPy, OpenCV and CPU or CUDA PyTorch."""

import hashlib
import json
import tempfile
import unittest
from pathlib import Path

import numpy as np
import torch

import examples
import fit_motion as fit
from build_capture import capture_weights, edit, observations
from motion_export import emit, layers, verify
from motion_plan import CASES, FRAMES, KINDS, PHASE_WIDTH, ROWS, WIDTH, setup


class Training(unittest.TestCase):
    def setUp(self):
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.root = Path(scratch.name)

    def test_families_and_splits(self):
        specs = [setup(i)[0] for i in range(CASES)]
        self.assertEqual(len({s["seed"] for s in specs}), CASES)
        for split, count in ((False, 192), (True, 32)):
            cases = [s for s in specs if s["validation"] is split]
            self.assertEqual(len(cases), count)
            self.assertEqual({s["scene"] for s in cases}, {"mix", "scrub"})
            self.assertEqual({s["kind"] for s in cases}, set(KINDS))
        for bad in (-1, CASES):
            with self.assertRaises(ValueError):
                setup(bad)

    def test_visibility_and_boundaries(self):
        # Exactly one row per current pixel, no sampling with replacement.
        # Of eight sites, a previous frame can legitimately help only one.
        w, h = 4, 2
        x = np.zeros((FRAMES, w * h, WIDTH), "<f2")
        x[:2, :, 31] = 1
        x[0, 5, 31] = 0
        x[1, :, 0] = np.arange(w * h)
        x.tofile(self.root / "predict.bin")
        flow = np.zeros((FRAMES, w * h, 2), "<f2")
        flow[1, 3, 0] = 1
        flow[1, 6, 1] = np.nan
        flow[1, 7, 0] = -9
        flow.tofile(self.root / "flow.bin")
        ids = np.zeros((FRAMES, w * h), "<u4")
        ids[1, 1] = 2
        ids.tofile(self.root / "instance.u32")
        overlay = np.zeros(ids.shape, "u1")
        overlay[1, 2], overlay[0, 4] = 1, 255
        overlay.tofile(self.root / "coverage.r8")
        np.zeros(ids.shape, "u1").tofile(self.root / "id.bin")
        np.zeros((*ids.shape, 4), "u1").tofile(self.root / "truth.rgba")
        locked = np.arange(FRAMES) < 2

        def read():
            a = examples.sample(self.root, w, h, locked, np.random.default_rng(97))
            self.assertEqual(a.shape, (w * h, ROWS))
            return a[a[:, 0].argsort()]

        rows = read()
        np.testing.assert_array_equal(rows[:, -5], np.arange(w * h) == 0)
        self.assertEqual(rows[7, -4], 0)
        self.assertEqual(rows[0, -4], 1)
        locked[0] = False
        self.assertFalse(read()[:, -5].any())
        locked[1] = False
        self.assertEqual(examples.sample(self.root, w, h, locked, np.random.default_rng(97)).shape, (0, ROWS))

    def test_dataset_pins(self):
        programs = {"chain": "c" * 64, "render": "d" * 64}
        rows = np.zeros((1, ROWS), "<f2")
        rows[0, 31] = 1
        for i in range(17):
            path = self.root / f"rows-{i:03}.npy"
            np.save(path, rows)
            meta = {"spec": setup(i)[0], "sha": examples.digest(path), "rows": 1, "programs": programs}
            path.with_suffix(".json").write_text(json.dumps(meta))
        (train, valid), sha, deps = fit.dataset(self.root, 17)
        self.assertEqual((len(train), len(valid)), (16, 1))
        self.assertEqual(deps, programs)
        self.assertEqual(sha, hashlib.sha256(bytes.fromhex(meta["sha"]) * 17).hexdigest())
        with self.assertRaisesRegex(ValueError, "both splits"):
            fit.dataset(self.root, 16)
        for delta, reason in (
            ({"sha": "0" * 64}, "mismatch"),
            ({"rows": 9}, "shape"),
            ({"programs": {"chain": "c" * 64}}, "hashes"),
            ({"programs": {**programs, "render": "e" * 64}}, "one capture"),
            ({"spec": {**meta["spec"], "kind": "other"}}, "mismatch"),
        ):
            path.with_suffix(".json").write_text(json.dumps({**meta, **delta}))
            with self.assertRaisesRegex(ValueError, reason):
                fit.dataset(self.root, 17)
        rows[0, -4] = 0.5
        np.save(path, rows)
        meta.update(sha=examples.digest(path))
        path.with_suffix(".json").write_text(json.dumps(meta))
        with self.assertRaisesRegex(ValueError, "masks"):
            fit.dataset(self.root, 17)

    def test_phase_width_and_filter_are_independent_of_validation(self):
        programs = {"chain": "c" * 64, "render": "d" * 64}
        rows = np.zeros((1, PHASE_WIDTH * 3 + 8), "<f2")
        rows[0, 31] = 1
        for i in range(28):
            path = self.root / f"rows-{i:03}.npy"
            rows[0, 87] = i
            np.save(path, rows)
            meta = {"spec": setup(i)[0], "sha": examples.digest(path), "rows": 1, "programs": programs}
            path.with_suffix(".json").write_text(json.dumps(meta))
        with self.assertRaisesRegex(ValueError, "shape"):
            fit.dataset(self.root, 28)
        with self.assertRaisesRegex(ValueError, "family"):
            fit.dataset(self.root, 28, phase=True, skip=["missing"])
        all_rows, sha, _ = fit.dataset(self.root, 28, phase=True)
        omit, other, _ = fit.dataset(self.root, 28, phase=True, skip=["blur"])
        self.assertEqual(sha, other)
        self.assertLess(len(omit[0]), len(all_rows[0]))
        np.testing.assert_array_equal(omit[1], all_rows[1])
        for i in omit[0][:, 87]:
            self.assertNotEqual(setup(int(i))[0]["kind"], "blur")

    def test_phase_predictor_layout(self):
        torch.manual_seed(9)
        net = fit.Model("sample", (16, 12), 32)
        with self.assertRaises(ValueError):
            fit.Model("sample", (16, 12), 8)
        with self.assertRaises(ValueError):
            fit.Model("ridge", (16, 12), 32)
        x = torch.randn(21, PHASE_WIDTH)
        x[:, 28] = .28
        c, w = net(x)
        features = torch.cat((x[:, :20], x[:, 32:36], x[:, 40:68]), -1)
        basis = torch.cat((x[:, 20:28], x[:, 36:40], x[:, 68:]), -1)
        torch.testing.assert_close(w, net.net(features.clamp(0, 2) * .875))
        fitted = (w.clamp(-.91, .91) * basis.clamp(-.75, .75)).sum(-1)
        torch.testing.assert_close(c, (.28 * fitted.clamp(-.61, .61)).clamp(-.155, .155))
        path = self.root / "phase.npz"
        np.savez(path, **{k: v.detach().numpy() for k, v in net.net.state_dict().items()})
        values = layers(path)
        text = emit(values)
        self.assertNotIn("mat4(", text)
        self.assertLess(verify(values, text), 2e-5)
        with self.assertRaisesRegex(ValueError, "column order"):
            verify(values, text.replace(" * a0.x", " * a0.y", 1))
        kernel = Path(__file__).with_name("phase_kernel.glsl").read_text()
        self.assertIn("mediump vec4 rawPhase(", kernel.replace("ZSR_PHASE ", "mediump "))
        self.assertIn("\nvec4 rawPhase(", kernel.replace("ZSR_PHASE ", ""))
        self.assertIn("\n    vec2 p = fract(pos);", kernel)
        with self.assertRaisesRegex(ValueError, "width"):
            fit.unpack(torch.zeros((17, PHASE_WIDTH * 3)))

    def test_export_every_shape(self):
        torch.manual_seed(12)
        for kind in fit.FEATURES:
            for n in (8, 12):
                net = fit.Model(kind, (8, 4), n)
                count = 256
                x = torch.randn((count, WIDTH))
                x[:, 28] = 0.4
                delta, _ = net(x)
                self.assertTrue((delta.abs() <= 0.155).all())
                x[:, 28] = 0.0
                self.assertFalse(net(x)[0].any())
                path = self.root / "params.npz"
                np.savez(path, **{k: v.detach().numpy() for k, v in net.net.state_dict().items()})
                vals = layers(path)
                text = emit(vals)
                self.assertIn("mat4(", text)
                self.assertEqual("ZSR_EXTRA" in text, n == 12)
                self.assertEqual("ZSR_TEXTURE" in text, kind == "texture")
                self.assertLess(verify(vals, text), 2e-5)
        vals[0][0][0, 0] += 100.0
        with self.assertRaisesRegex(ValueError, "differ"):
            verify(vals, text)
        with self.assertRaises(ValueError):
            fit.Model(hidden=(7, 4))

    def test_masked_loss(self):
        net = fit.Model()
        x = torch.zeros((3, ROWS))
        loss = fit.loss(net, x, 0.5, 0.5)
        x[:, -7:-5] = 1.0
        self.assertAlmostEqual(float(fit.loss(net, x, 0.5, 0.5).detach()), float(loss.detach()))
        for i in (-5, -4):
            x[:, i] = 1
            self.assertGreater(float(fit.loss(net, x, 0.5, 0.5).detach()), float(loss.detach()) + 100.0)
            x[:, i] = 0

    def test_predictor_recording_and_control_share_the_phase_extractor(self):
        template = Path(__file__).with_name("capture.glsl").read_text()
        compact = template[template.index("float zsr_learn(") :]
        expanded = compact.replace("vec4 s0", "vec4 a5, mediump vec4 s0")
        helper = "\nvec4 rawPhase() { return vec4(1.); }\n"
        for signature, tail in ((compact, ""), (expanded, helper)):
            with self.subTest(raw=bool(tail)):
                code = signature[:signature.index("{")] + "{\n    return .25;\n}\n" + tail
                capture = capture_weights(code, template, False)
                control = capture_weights(code, template, True)
                for shader in (capture, control):
                    self.assertIn(signature[:signature.index("{")], shader)
                    self.assertIn("return 0.;", shader)
                    self.assertNotIn("return .25;", shader)
                    self.assertTrue(shader.endswith(tail))
                self.assertEqual(capture.count("    record4("), 7)
                self.assertNotIn("record4", control)
                self.assertNotIn("buffer Examples", control)
        for bad in ("", compact + compact):
            with self.assertRaises(ValueError):
                capture_weights(bad, template, False)

    def test_capture_columns_are_written_once_with_or_without_raw_taps(self):
        for raw in (False, True):
            with self.subTest(raw=raw):
                gate = "" if raw else "rawAmount * "
                taps = "vec4 patchY = gather(); float ridge = 0.; vec4 y0 = rawPhase();\n" if raw else ""
                anchor = "        shown.x += " + gate + "clamp(result * world, -.155, .155);"
                recorded = observations(taps + anchor)
                self.assertEqual(recorded.count("vec4 patchY ="), 1)
                self.assertEqual(recorded.count("float ridge ="), 1)
                self.assertTrue(recorded.endswith(anchor))
                for i in range(7, 11):
                    self.assertEqual(recorded.count(f"record4({i},"), 1)

    def test_instrumentation_rejects_missing_or_repeated_anchor(self):
        self.assertEqual(edit("abc", "b", "B"), "aBc")
        for bad in ("ac", "abbc"):
            with self.assertRaises(ValueError):
                edit(bad, "b", "B")


if __name__ == "__main__":
    unittest.main()
