"""Check exhaustive integer-kernel scans without repeating a million prepares."""

import hashlib
import itertools
import json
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
SPATIAL = ROOT / "spatial"
HEADER = ROOT / "npu_sr/knot_weights.h"

if np is not None:
    with patch.dict(sys.modules), patch.object(sys, "path", [str(SPATIAL), *sys.path]):
        import kernel_domain as grid


@unittest.skipIf(np is None, "NumPy required")
class KernelDomain(unittest.TestCase):
    def test_rectangle(self):
        x, y = range(480, 484), range(1078, 1081)
        pairs = set()
        for axis in ("width", "height"):
            for line in grid.lines(x, y, axis):
                for (w, h), (u, v) in itertools.pairwise(line):
                    self.assertEqual(
                        (u - w, v - h), (1, 0) if axis == "width" else (0, 1)
                    )
                    pairs.add(((w, h), (u, v)))
        self.assertEqual(len(pairs), 17)
        self.assertIn(((482, 1080), (483, 1080)), pairs)
        self.assertIn(((480, 1078), (480, 1079)), pairs)
        for bad in (
            (range(479, 484), y, "width"),
            (range(480, 484, 2), y, "height"),
            (x, range(270, 271), "height"),
            (x, range(1080, 1082), "height"),
            (x, y, "typo"),
        ):
            with self.assertRaises(ValueError):
                list(grid.lines(*bad))
        for pct in (False, -1, 1.25, 101):
            with self.assertRaises(ValueError):
                grid.run(None, None, pct)

    def test_ties_and_unchanged_codes(self):
        def repeated(probe, p, sweeps):
            n = sum(len(row) - 1 for row in sweeps.values())
            x = np.zeros((n, 4, 5))
            x[:, :, 4] = 4.0
            x[:, 2] = [0, 1, 1.0e-5, 1.0e-10, 1.0]
            x[:, 3] = [2, 0, 0.01, 0.0004, 0.25]
            return x

        with patch.object(grid.kernels, "collect", side_effect=repeated):
            a, b, c, d = grid.axis_stats(
                None, 0, range(640, 644), range(359, 364), "height", chunks=3
            )
        self.assertEqual(a["kernel"], "first")
        self.assertEqual({**a, "kernel": "second"}, b)
        for key in ("rms_pair", "max_pair", "weight_pair"):
            self.assertIsNone(a[key])
            self.assertEqual(d[key], [[640, 359], [640, 360]])
        self.assertIsNone(c["max_pair"])
        self.assertEqual(c["scale_steps"], 16)
        self.assertEqual(c["physical_steps"], 16)
        self.assertAlmostEqual(c["rms_fraction"], 1.0e-5)
        self.assertEqual(d["count"], 32)
        self.assertAlmostEqual(d["max_rms_fraction"], 0.04)

    def test_header_change(self):
        with tempfile.TemporaryDirectory() as tmp:
            f = Path(tmp) / "copy"
            f.write_bytes(b"first")

            def change(*args):
                f.write_bytes(b"next")

            with (
                patch.object(grid.kernels, "verify", side_effect=change),
                patch.object(grid, "axis_stats", return_value=[]),
                self.assertRaisesRegex(ValueError, "changed during"),
            ):
                grid.run(f, f)

    @unittest.skipUnless(shutil.which("g++"), "C++17 required")
    def test_every_boundary_with_a_real_probe(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "weights"
            subprocess.run(
                [
                    "g++",
                    "-I",
                    ROOT / "npu_sr",
                    "-std=c++17",
                    "-ffp-contract=off",
                    SPATIAL / "kernel_steps.cpp",
                    "-o",
                    exe,
                ],
                check=True,
            )
            x, y = range(1277, 1283), range(718, 723)
            for axis in ["width", "height"]:
                lines = dict(enumerate(grid.lines(x, y, axis)))
                raw = grid.kernels.collect(exe, 10, lines)
                expected = grid.kernels.summary(raw)
                for batch in [1, 3, 9]:
                    actual = grid.axis_stats(exe, 10, x, y, axis, chunks=batch)
                    for i, (row, want) in enumerate(zip(actual, expected, strict=True)):
                        for k, v in want.items():
                            if isinstance(v, float):
                                self.assertAlmostEqual(row[k], v, places=12)
                            else:
                                self.assertEqual(row[k], v)
                        for key, field, col in [
                            ("max_pair", "max", 0),
                            ("weight_pair", "max_weight_change", 2),
                            ("rms_pair", "max_rms_fraction", 3),
                        ]:
                            pair = row[key]
                            if pair is None:
                                self.assertEqual(row[field], 0)
                                continue
                            d = grid.kernels.collect(exe, 10, {"pair": pair})[0, i]
                            value = d[col] if col != 3 else np.sqrt(d[3] / d[4])
                            self.assertAlmostEqual(value, row[field], places=12)

    def test_baseline(self):
        source = ROOT / "measurements/evidence/spatial/kernel-domain-28.json"
        d = json.loads(source.read_bytes())
        self.assertEqual(d["header"], hashlib.sha256(HEADER.read_bytes()).hexdigest())
        self.assertEqual(d["sharp"], 0)
        self.assertEqual(d["output"], [1920, 1080])
        self.assertEqual(d["minimum"], [480, 270])
        self.assertEqual(d["sizes"], 1441 * 811)
        for axis, count in (("width", 1440 * 811), ("height", 1441 * 810)):
            self.assertEqual(
                [r["kernel"] for r in d[axis]], ["first", "second", "third", "head"]
            )
            for row in d[axis]:
                self.assertEqual(row["steps"], count)
                self.assertGreater(row["changed"], 0)
                self.assertLessEqual(row["changed"], row["steps"])
                self.assertLessEqual(row["count"], row["changed"] * row["max"])
                self.assertGreaterEqual(row["count"], row["changed"])
                self.assertGreater(row["rms_fraction"], 0)
                self.assertLessEqual(row["rms_fraction"], row["max_rms_fraction"])


if __name__ == "__main__":
    unittest.main()
