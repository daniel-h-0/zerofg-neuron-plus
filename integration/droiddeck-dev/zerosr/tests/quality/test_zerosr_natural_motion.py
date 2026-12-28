"""Rebuild the pans and check luma scores against the same registered sites."""

import copy
import hashlib
import itertools
import json
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

try:
    import numpy as np
except ImportError:
    np = None

ROOT = Path(__file__).resolve().parents[2]
FILES = ROOT / "measurements/evidence/temporal"
if np is not None:
    sys.path.insert(0, str(ROOT / "temporal_bench"))
    try:
        import natural_controls as controls
        import natural_motion as bench
        import natural_scores as score
    finally:
        sys.path.pop(0)


@unittest.skipIf(np is None, "NumPy required")
class RegisteredMotion(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.data = json.loads((FILES / "natural-motion-27.json").read_bytes())
        cls.rows = score.audit(cls.data, FILES)
        cls.controls = json.loads((FILES / "natural-controls-27.json").read_bytes())

    def test_sampler_tracks_integer_and_fractional_motion(self):
        y, x = np.mgrid[:24, :36]
        frame = (2 * x + 3 * y + 5).astype("u1")
        for side in (3, 4):
            area = bench.sample(frame, side, side)
            middle = bench.sample(frame, side, side - 2)
            np.testing.assert_array_equal(area, middle)
            for dx, dy in ((0, 0), *bench.OFFSETS):
                actual = bench.sample(frame, side, side, side * dx, side * dy)

                def coord(n, d, step=side):
                    return np.arange(0, n, step) + 0.5 * (step - 1) - step * d

                expected = 2 * coord(36, dx)[None, :] + 3 * coord(24, dy)[:, None] + 5
                np.testing.assert_array_equal(
                    actual[1:-1, 1:-1], np.rint(expected[1:-1, 1:-1])
                )
        self.assertEqual([bench.travel(0, i) for i in (19, 20, 31)], [0, 1, 12])
        self.assertEqual([bench.travel(1, i) for i in (19, 20, 31)], [0, -1, -12])
        for invalid in [(5, 1), (3, 4), (3, 0)]:
            with self.assertRaises(ValueError):
                bench.sample(frame, *invalid)

    def test_reference_interiors_stay_put(self):
        y = np.arange(1080 * 1920, dtype="u4").reshape(1080, 1920)
        pieces = bench.patches(y, 0)
        self.assertEqual(pieces.shape, (12, 16, 84, 96))
        truth = bench.interior(pieces)
        self.assertEqual(truth.shape, (12, 16, 60, 72))
        for tx in (-12, -1, 0, 1, 12):
            trial = bench.patches(np.roll(y, tx, 1), tx)
            np.testing.assert_array_equal(bench.interior(trial), truth)
            self.assertFalse(bench.fine(trial.astype("f8")).any())

    def test_paired_results(self):
        self.assertEqual(len(self.rows), 72)
        expected = [
            [
                (30.430, 30.429, 6.495, 0),
                (30.336, 30.335, 6.343, 0),
                (30.436, 30.434, 6.090, 0),
            ],
            [
                (33.080, 31.254, 4.222, 23),
                (34.431, 32.355, 3.389, 6),
                (34.432, 32.416, 3.328, 6),
            ],
            [
                (31.657, 31.658, 2.671, 0),
                (31.648, 31.647, 2.784, 0),
                (31.762, 31.762, 2.652, 0),
            ],
            [
                (32.136, 31.971, 1.272, 3),
                (32.757, 32.313, 1.557, 0),
                (32.779, 32.395, 1.543, 0),
            ],
            [
                (30.866, 30.863, 7.025, 0),
                (30.573, 30.565, 7.321, 0),
                (30.699, 30.691, 7.115, 0),
            ],
            [
                (36.128, 33.561, 4.010, 7),
                (37.752, 33.065, 5.273, 7),
                (37.763, 33.124, 5.223, 7),
            ],
            [
                (33.512, 33.506, 2.342, 0),
                (33.590, 33.584, 2.478, 0),
                (33.721, 33.714, 2.431, 0),
            ],
            [
                (34.478, 34.309, 1.444, 0),
                (35.094, 34.719, 1.869, 0),
                (35.124, 34.848, 1.882, 0),
            ],
        ]
        for settings, want in zip(
            itertools.product(score.SIDES, score.FLAGS, score.FLAGS),
            expected,
            strict=True,
        ):
            got = []
            for role in score.ARMS:
                rest = score.group(self.rows, *settings, role, "rest")
                pan = score.group(self.rows, *settings, role, "pan")
                got.append(
                    (
                        round(rest["psnr"], 3),
                        round(pan["psnr"], 3),
                        round(pan["motion"], 3),
                        pan["wrong"],
                    )
                )
            self.assertEqual(got, want)
        late = [score.group(self.rows, 3, False, True, k, "late") for k in score.ARMS]
        self.assertEqual([a["wrong"] for a in late], [1, 0, 0])
        self.assertEqual([round(a["psnr"], 3) for a in late], [34.060, 33.627, 33.695])

    def test_full_repeat_is_retained_and_bounded(self):
        duplicates = [r["results"] for r in self.rows if r["case"][1] == 3]
        self.assertEqual(len(duplicates), 36)
        self.assertEqual(
            sum(r["full"]["picture"] != r["repeat"]["picture"] for r in duplicates), 30
        )
        self.assertTrue(
            all(r["full"]["phase"] == r["repeat"]["phase"] for r in duplicates)
        )
        for cover, jitter in itertools.product(score.FLAGS, repeat=2):
            a, b = [
                score.group(self.rows, 3, cover, jitter, k, "pan")
                for k in ("full", "repeat")
            ]
            self.assertLess(abs(a["psnr"] - b["psnr"]), 0.00004)
            self.assertLess(abs(a["motion"] - b["motion"]), 0.00015)

    def test_repeated_integer_inputs_keep_order_and_use_the_same_reply(self):
        def replay(_model, src, dst):
            dst.write(src.read()[::-1])

        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            with (
                mock.patch.object(bench, "OUTPUT", (4, 4)),
                mock.patch.object(bench, "FRAMES", 3),
                mock.patch.object(
                    controls.specialist_ref, "replay", side_effect=replay
                ) as run,
            ):
                (root / "luma").write_bytes(b"abcd1234abcd")
                controls.residuals(root, None, 4)
                self.assertEqual((root / "residuals").read_bytes(), b"dcba4321dcba")
                self.assertEqual(run.call_count, 2)
                for wrong in (b"abcd1234abc", b"abcd1234abcd!"):
                    (root / "luma").write_bytes(wrong)
                    (root / "residuals").unlink()
                    with self.assertRaises(ValueError):
                        controls.residuals(root, None, 4)

    def test_matched_controls_use_the_current_sharpening_and_packet_kind(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            (folder / "labels").touch()
            report = SimpleNamespace(
                stdout="",
                stderr=f"Grid dispatches or matched responses: {bench.FRAMES}\n",
            )
            with (
                mock.patch.object(bench.qualify, "run", return_value=report) as run,
                mock.patch.object(
                    bench.qualify, "check_replay", return_value=0
                ) as locks,
            ):
                for history in (False, True):
                    locks.return_value = bench.FRAMES - 7 if history else 0
                    bench.run(Path("control"), folder, 4, history, "matched")
                    args = run.call_args.args[0]
                    self.assertIn("grid=full", args)
                    self.assertIn("sharp=0.20" if history else "sharp=0", args)
                    for role, suffix in (
                        ("worker", "knots"),
                        ("specialist", "residuals"),
                    ):
                        with self.assertRaisesRegex(ValueError, "response order"):
                            bench.run(Path("control"), folder, 4, history, role)
                        flag = ("acc_" if history else "") + suffix + "="
                        self.assertTrue(run.call_args.args[0][-1].startswith(flag))
                with self.assertRaises(ValueError):
                    bench.run(Path("control"), folder, 4, True, "unexpected")

    def test_pans_isolate_corrections_from_display_and_phase(self):
        rows = controls.audit(self.controls, FILES)
        self.assertEqual(len(rows), 72)
        expected = {
            "neutral": (33.2632, 4.6676, (0, 0)),
            "full_r7": (33.5283, 4.5793, (9, 9)),
            "npu13_r7": (33.1477, 4.9606, (0, 0)),
            "gpu": (33.0654, 5.2734, (0, 0)),
            "npu": (33.1245, 5.2232, (0, 0)),
        }
        for role, values in expected.items():
            _, pan, wins = controls.summary(rows, (3, False, True), role)
            self.assertEqual(
                (round(pan["psnr"], 4), round(pan["motion"], 4), wins), values
            )
        for key in itertools.product(score.SIDES, score.FLAGS, score.FLAGS):
            for role in ("gpu", "npu"):
                rest, pan, wins = controls.summary(rows, key, role)
                for values, period in ((rest, "rest"), (pan, "pan")):
                    self.assertEqual(values, score.group(self.rows, *key, role, period))
                if key[1]:
                    self.assertEqual(wins, (9, 0))
                if role == "gpu":
                    self.assertEqual(wins[1], 0)
            full = controls.summary(rows, key, "full_r7")
            self.assertEqual(full[-1][0], 9)
            if key[:2] == (3, False):
                self.assertEqual(full[-1], (9, 9))
        with self.assertRaisesRegex(ValueError, "incomplete"):
            controls.summary(rows[:-1], (3, True, True), "gpu")

    def test_control_mismatch_fails(self):
        for issue in (
            "phase",
            "evidence",
            "binary",
            "source",
            "input",
            "labels",
            "swapped",
            "reused",
            "missing",
            "fraction",
            "extra",
            "pixel",
        ):
            data = copy.deepcopy(self.controls)
            a, b = data["rows"][:2]
            result = b["results"]["neutral"]
            if issue == "phase":
                result["phase"] = "1" * (bench.FRAMES - 7)
            elif issue == "binary":
                data["files"]["control"] = data["files"]["current"]
            elif issue == "evidence":
                data["models"] = data["motion"]
            elif issue == "source":
                b["source"] = b["truth"]
            elif issue in ("input", "labels"):
                b["inputs"][issue] = a["inputs"][issue]
            elif issue == "swapped":
                result["picture"] = b["results"]["full_r7"]["picture"]
            elif issue == "reused":
                b["residuals"] = a["residuals"]
            elif issue == "missing":
                del b["results"]["npu13_r7"]
            elif issue == "fraction":
                b["case"][2] = 0
            elif issue == "extra":
                data["rows"].append(b)
            elif issue == "pixel":
                result["metrics"][0][3] += 1
            with self.subTest(issue=issue), self.assertRaises(ValueError):
                controls.audit(data, FILES)

    def test_inconsistent_records_fail(self):
        for issue in (
            "lost",
            "extra",
            "same",
            "wrong",
            "static",
            "bad_order",
            "truth",
            "repeat",
            "phase",
            "build",
        ):
            data = copy.deepcopy(self.data)
            r = data["rows"][0]
            other = data["rows"][1]
            current = r["results"]["gpu"]
            if issue == "lost":
                data["rows"].pop()
            elif issue == "extra":
                data["rows"].append(r)
            elif issue == "same":
                other["inputs"]["input"] = r["inputs"]["input"]
            elif issue == "wrong":
                current["metrics"][0][2] = 0.00001
            elif issue == "static":
                current["metrics"][0][1] = 1.0
            elif issue == "truth":
                r["truth"] = "1" * 64
            elif issue == "repeat":
                del data["rows"][4]["results"]["repeat"]
            elif issue == "bad_order":
                data["rows"][:2] = [other, r]
            elif issue == "phase":
                other["results"]["gpu"]["phase"] = "3" * 25
            elif issue == "build":
                data["files"]["current"] = hashlib.sha256(b"different").hexdigest()
            with self.subTest(issue=issue), self.assertRaises(ValueError):
                score.audit(data, FILES)


if __name__ == "__main__":
    unittest.main()
