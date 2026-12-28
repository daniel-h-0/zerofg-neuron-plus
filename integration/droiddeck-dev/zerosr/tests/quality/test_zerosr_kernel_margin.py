"""Exercise hidden int8 rounding margins on a small synthetic gain table."""

import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

try:
    import numpy as np
except ImportError:
    np = None

ROOT = Path(__file__).resolve().parents[2]

PROBE = ROOT / "spatial/kernel_steps.cpp"

if np is not None:
    with (
        patch.dict(sys.modules),
        patch.object(sys, "path", [str(ROOT / "spatial"), *sys.path]),
    ):
        import kernel_margin as k
        import kernel_steps as steps


def fixture():
    rng = np.random.default_rng(1256)
    shape = [(32, 1, 5, 5), (16, 32, 3, 3), (16, 16, 3, 3)]
    m = {"shape": k.htp.NPU5_SHAPE, "last": np.zeros((6, 4, 16), "f4")}
    for i, dims in enumerate(shape):
        t = np.zeros((6, *dims), "f4")
        t[0] = rng.normal(0, 0.2, dims)
        m[f"w.{i}"] = t
        m[f"slope.{i}"] = rng.uniform(0.05, 0.25, dims[0]).astype("f4")
    _, b = k.inspect_model(m)
    weights = rng.uniform(-100, 100, shape[2])
    weights[:, 0, 0, 0] = 127
    weights[:, 1, 1, 1] = 44.5003
    u = m["w.2"]
    u[0] = weights / (40 * b)
    g = rng.uniform(-0.08, 0.08, (5, 16, 1, 1, 1))
    u[1:] = u[0] * g
    return m


@unittest.skipIf(np is None, "NumPy required")
class Margin(unittest.TestCase):
    def test_keeps_integer_direction_and_norm(self):
        m = fixture()
        out, row = k.adjust(m)
        self.assertGreaterEqual(row["before"]["unresolved"], 16)
        self.assertEqual(row["after"]["unresolved"], 0)
        self.assertGreater(row["after"]["min_slack"], 0.007)
        self.assertEqual(row["after"]["codes_sha256"], row["before"]["codes_sha256"])
        self.assertLess(row["max_nudge"], 0.015)
        self.assertLess(row["relative_norm"], 1e-7)
        self.assertEqual(row["relative_peak"], 0)
        for field in m.keys() - {"w.2"}:
            np.testing.assert_array_equal(out[field], m[field])
        self.assertEqual(k.measure(m), row["before"])

    def test_refuses_moving_directions_or_unsafe_gain(self):
        for i in (0, 1):
            m = fixture()
            m[f"w.{i}"][3, 0, 0, 2, 1] = 1e-9
            with self.assertRaisesRegex(ValueError, "fixed"):
                k.measure(m)
        m = fixture()
        m["w.2"][1, 0, 0, 1, 1] += 0.01
        with self.assertRaisesRegex(ValueError, "common directions"):
            k.adjust(m)
        m = fixture()
        m["w.2"][3] = -1.1 * m["w.2"][0]
        with self.assertRaisesRegex(ValueError, "bound gain"):
            k.measure(m)
        m = fixture()
        m["w.2"][0, 0] = 0
        with self.assertRaisesRegex(ValueError, "empty"):
            k.measure(m)

    def test_samples_cover_offsets_and_controls(self):
        data = k.samples(1025, 149)
        self.assertEqual(data.shape, (1025, 5))
        np.testing.assert_array_equal(k.samples(1025, 149), data)
        self.assertTrue((data[:, :2] > 0).all())
        self.assertTrue((data[:, :2] <= data[:, 2:4]).all())
        self.assertTrue((data[:, :2] * 4 < data[:, 2:4]).any())
        self.assertTrue((data[1::7, :2] == data[1::7, 2:4]).all())
        self.assertTrue({0, 10, 100}.issubset(set(data[:, -1])))
        with self.assertRaisesRegex(ValueError, "positive"):
            k.samples(0, 149)

    @unittest.skipUnless(shutil.which("g++"), "C++17 required")
    def test_real_builder_and_crossed_inputs(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            header = root / "knot_weights.h"
            header.write_text(k.htp.header(fixture()))
            model, _ = k.adjust(k.htp.read(header))
            header.write_text(k.htp.header(model))
            report = k.measure(k.htp.read(header))
            self.assertEqual(report["unresolved"], 0)
            shutil.copyfile(ROOT / "npu_sr/knot_model.h", root / "knot_model.h")
            main = PROBE
            binary = root / "probe"
            subprocess.run(
                ["g++", "-std=c++17", "-O2", "-I", root, main, "-o", binary], check=True
            )
            with patch.dict(sys.modules, kernel_steps=steps):
                check = k.compare(header, [binary], 1025, 349)
                self.assertTrue(check["stable"])
                probe = check["builds"][0]
                self.assertEqual(probe["anchor"][2], report["codes_sha256"])
                self.assertEqual(probe["different_cases"][:3], [0, 0, 0])
                self.assertEqual(probe["first"][:3], [None, None, None])
                # Verify the fingerprint includes slopes even when the kernels match.
                model["slope.2"] *= 0.95
                header.write_text(k.htp.header(model))
                with self.assertRaisesRegex(ValueError, "header differ"):
                    k.compare(header, [binary], 8, 349)
