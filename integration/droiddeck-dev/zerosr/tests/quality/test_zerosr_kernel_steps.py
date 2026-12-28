"""Detect wrong weight tables, cross-path comparisons and missing NPU steps."""

import hashlib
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
        import kernel_steps as study


@unittest.skipIf(np is None, "NumPy required")
class KernelSteps(unittest.TestCase):
    def test_pins_and_partition(self):
        paths = study.steps.intervals()
        evidence = ROOT / "measurements/evidence/spatial/kernel-steps-28.json"
        source = json.loads(evidence.read_bytes())
        self.assertEqual(
            source["header"], hashlib.sha256(HEADER.read_bytes()).hexdigest()
        )
        self.assertEqual(set(source["sweeps"]), {"0", "10", "100"})
        for load, sweeps in source["sweeps"].items():
            self.assertEqual(set(sweeps), {"all", *paths})
            for name, path in paths.items():
                for value in sweeps[name]:
                    self.assertEqual(value["steps"], len(path) - 1)
                    self.assertTrue(0 <= value["changed"] <= value["steps"])
            self.assertEqual(
                [v["kernel"] for v in sweeps["all"]],
                ["first", "second", "third", "head"],
            )
            for index, all_steps in enumerate(sweeps["all"]):
                for count in [
                    "steps",
                    "count",
                    "changed",
                    "scale_steps",
                    "scale_count",
                ]:
                    self.assertEqual(
                        all_steps[count],
                        sum(sweeps[path][index][count] for path in paths),
                    )
                for peak in ["max", "max_weight_change"]:
                    self.assertEqual(
                        all_steps[peak],
                        max(sweeps[path][index][peak] for path in paths),
                    )
                self.assertEqual(all_steps["steps"], 8187)
                self.assertTrue(0 < all_steps["rms_fraction"] < 0.01)
            if load == "0":
                self.assertEqual(
                    [x["count"] for x in sweeps["all"]], [66786, 203049, 246834, 19160]
                )

    def test_codes_and_quantizer_scales_are_separate(self):
        # Three steps with changes to codes, only scales, and both.
        table = np.zeros((3, 4, 5))
        table[:, :, 4] = 3.0
        table[:, 1, :] = [[2, 0, 1, 2, 4], [0, 3, 0.5, 0.25, 4], [5, 2, 1, 0.75, 4]]
        first, second, *_ = study.summary(table)
        self.assertEqual(first["changed"], 0)
        self.assertEqual((second["changed"], second["count"], second["max"]), (2, 7, 5))
        self.assertEqual((second["scale_steps"], second["scale_count"]), (2, 5))
        self.assertEqual(second["rms_fraction"], 0.5)

    def test_malformed_table(self):
        with (
            patch.object(study.subprocess, "check_output", return_value=b"bad"),
            self.assertRaisesRegex(ValueError, "differ"),
        ):
            study.verify("dummy", HEADER)
        for number in [b"nan", b"-1", b"1.1", b"2000", b"0"]:
            row = [b"1", b"0", b"1", b"1", b"1"] * 4
            row[0] = number
            data = b" ".join(row)
            with (
                patch.object(study.subprocess, "check_output", return_value=data),
                self.assertRaises(ValueError),
            ):
                study.collect("dummy", 10, {"two": [(960, 540), (961, 540)]})
        with self.assertRaises(ValueError):
            study.collect("dummy", 0, {"short": [(959, 540)]})

    @unittest.skipUnless(shutil.which("g++"), "C++17 required")
    def test_cpp_resets_at_each_path_boundary(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "probe"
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
            study.verify(exe, HEADER)
            x = (1280, 720)
            y = (960, 540)
            z = (961, 540)
            seen = study.collect(exe, 0, {"a": [x, x], "b": [y, z, z]})
            self.assertEqual(seen.shape, (3, 4, 5))
            self.assertFalse(seen[[0, 2], :, :4].any())
            self.assertTrue((seen[1, :, 2] > 0).all())
            self.assertTrue(
                np.array_equal(seen[1], study.collect(exe, 0, {"a": [y, z]})[0])
            )
            for bad in [b"960 540 1920 1080 0 0", b"0 1 2 3 100 1", b"1 2 3 4"]:
                self.assertNotEqual(
                    subprocess.run([exe], input=bad, check=False).returncode, 0
                )


if __name__ == "__main__":
    unittest.main()
