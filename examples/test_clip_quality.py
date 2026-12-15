"""Test temporal alignment with tiny frames and check the published clip totals."""
import json
from pathlib import Path
import subprocess
import tempfile
from unittest import TestCase
from unittest.mock import patch

import numpy as np

if __package__:
    from . import clip_quality as quality
else:
    import clip_quality as quality


class QualityTests(TestCase):
    def setUp(self):
        self.src = np.zeros((37, 2, 4, 4), dtype=np.uint8)
        self.src[..., 0] = np.arange(37)[:, None, None]
        self.src[..., 3] = 255

    def run_case(self, count, gap, damage=True, fault=None):
        def draw(exe, src, mode, factor, frames):
            slots = np.arange((frames-2)//factor+1)[:, None]*factor+np.arange(1, factor)
            out = src[slots].copy()
            if mode == 64 and damage:
                out[0, 0, 0, 0, 2] = 120
            return out

        check = []
        for i in range(1, count):
            if i % gap:
                changed = i == 1 and damage
                check.append(dict(gap=gap, frame=i-i%gap, phase=i%gap, changed=changed,
                                  abs63=0, large63=0, abs64=120*changed, large64=int(changed)))
        if fault:
            check[0][fault] += 1
        calls = []

        def score(ref, rgb):
            self.assertTrue(np.array_equal(ref, self.src[:count, ..., :3]))
            self.assertTrue(np.array_equal(ref[::gap], rgb[::gap]))
            calls.append(int(rgb[1, 0, 0, 2]))
            return [(5, [100-len(calls)]*7)]

        with patch.object(quality, "render", side_effect=draw):
            a, b = quality.replay(self.src, None, 64, gap, count, check, score)
        self.assertEqual((a["mode"], b["mode"]), (63, 64))
        self.assertEqual(a["generated"], count-len(range(0, count, gap)))
        self.assertEqual(a["reference"], a["sha256"])
        self.assertEqual(b["changed"], int(damage))
        self.assertEqual(b["pixels"], int(damage))
        self.assertEqual(a["sha256"] == b["sha256"], not damage)
        self.assertEqual(calls, [0, 120] if damage else [])
        self.assertEqual((a["qmean"], b["qmin"]), (99, 98) if damage else ("", ""))

    def test_all_factors(self):
        for count in (19, 20, 21, 24, 25, 30, 37):
            for factor in (2, 3, 4):
                self.run_case(count, factor)
                self.run_case(count, factor, False)

    def test_mismatched_replay(self):
        for key in ("phase", "abs63", "abs64", "large64", "changed"):
            with self.subTest(key=key), self.assertRaises(ValueError):
                self.run_case(24, 4, key != "changed", key)

    def test_score_order_and_trim(self):
        for count in (19, 20, 21, 24, 30, 37):
            for gap in (2, 3, 4):
                text = "frame,gap,phase,mode,abs,large,changed\n"
                for start in range(0, count-1, gap):
                    for mode in (63, 64):
                        for phase in range(1, gap):
                            text += f"{start},{gap},{phase},{mode},{mode+phase},1,{mode-63}\n"
                result = quality.read_scores(text, count, gap, 64, 8)
                self.assertEqual([(r["frame"], r["phase"]) for r in result],
                                 quality.schedule(count, gap))
                self.assertTrue(all(r["abs64"]-r["abs63"] == 1 and r["changed"] == 1 for r in result))
                for fault in (text + text, text.rsplit("\n", 2)[0], text.replace(",63,", ",64,", 1)):
                    with self.assertRaises(ValueError):
                        quality.read_scores(fault, count, gap, 64, 8)

    def test_receipt_binds_source_renderer_and_window(self):
        # A three-frame window needs two endpoints and one generated sample.
        src = self.src[:3].copy()
        text = (b"frame,gap,phase,mode,abs,large,changed\n"
                b"0,2,1,63,0,0,0\n0,2,1,64,0,0,0\n")
        with tempfile.TemporaryDirectory() as tmp, patch.object(quality, "window", return_value=src):
            exe = Path(tmp) / "renderer"
            receipt = Path(tmp) / "scores.json"
            exe.write_bytes(b"version A")
            args = (exe, Path(tmp) / "input", receipt, 720, 2, 3, 64)
            result = subprocess.CompletedProcess([], 0, stdout=text)
            with patch.object(quality.subprocess, "run", return_value=result) as invoke:
                quality.run("record", *args)
                with self.assertRaises(ValueError):
                    quality.run("record", *args)
                invoke.assert_called_once()
            expected = json.loads(receipt.read_text(encoding="utf-8"))
            with patch.object(quality, "render", return_value=src[1:2, None]) as draw:
                replay = quality.run("verify", *args)
                self.assertEqual(replay["input_sha256"], expected["input_sha256"])
                self.assertEqual([r["changed"] for r in replay["results"]], [0, 0])
                draw.reset_mock()
                src[0, 0, 0, 0] += 1
                with self.assertRaises(ValueError):
                    quality.run("verify", *args)
                src[0, 0, 0, 0] -= 1
                with self.assertRaises(ValueError):
                    quality.run("verify", *args[:-1], 63)
                exe.write_bytes(b"version B")
                with self.assertRaises(ValueError):
                    quality.run("verify", *args)
                draw.assert_not_called()

    def test_missing_endpoint(self):
        with self.assertRaises(ValueError):
            quality.sequence(self.src[:24], np.zeros((6, 3, 2, 4, 4), "u1"), 4, 24)

    def test_mode_65_gallery(self):
        directory = Path(__file__).resolve().parents[1] / "docs" / "progress"
        scores = json.loads((directory / "frame-scores-65.json").read_text(encoding="utf-8"))
        table = json.loads((directory / "measurements.json").read_text(encoding="utf-8"))
        self.assertEqual(scores.keys(), table["scores"].keys())
        for name, rows in scores.items():
            gap = int(name[-1])
            with self.subTest(route=name):
                pair = table["scores"][name]
                count = 1 + (23 // gap) * gap
                schedule = quality.schedule(count, gap)
                errors, severe = [], []
                for mode in (64, 65):
                    mode_rows = [r for r in rows if r["mode"] == mode]
                    self.assertEqual([(r["frame"], r["phase"]) for r in mode_rows], schedule)
                    errors.append(np.array([r["abs"] for r in mode_rows]))
                    severe.append(sum(r["large"] for r in mode_rows))
                    mae = errors[-1].mean() / (1280 * 720 * 3)
                    self.assertEqual(round(float(mae), 5), pair["mae"][str(mode)])
                summary = pair["mode65_vs_64"]
                self.assertEqual(summary["images"], len(schedule))
                self.assertEqual(summary["lower"], int((errors[1] < errors[0]).sum()))
                self.assertEqual(summary["higher"], int((errors[1] > errors[0]).sum()))
                self.assertEqual(summary["fewer_severe"], severe[0] - severe[1])
                same = sum(r["changed"] == 0 for r in mode_rows)
                self.assertEqual(summary["identical_frames"], same)
                self.assertEqual(same == len(schedule), pair["sha256"]["64"] == pair["sha256"]["65"])

    def test_openmw_windows(self):
        # Recompute the window summaries without the recordings or the model.
        path = Path(__file__).with_name("clip-quality.json")
        windows = json.loads(path.read_text(encoding="utf-8"))["windows"]
        self.assertEqual(len(windows), 6)
        for window in windows:
            with self.subTest(route=window["route"]):
                slots = window["generated_slots"]
                gap = window["gap"]
                times = [start+phase for start, phase in quality.schedule(window["frames"], gap)]
                self.assertEqual([s["frame"] for s in slots], times)
                height = window["height"]
                pixels = len(slots)*height*(height*16//9)
                changed = sum(s["changed"] > 0 for s in slots)
                a, b = window["results"]
                self.assertEqual(a["reference"], b["reference"])
                self.assertEqual(a["sha256"] == b["sha256"], changed == 0)
                for item in (a, b):
                    mode = item["mode"]
                    self.assertEqual(item["generated"], len(slots))
                    self.assertEqual(item["changed"], changed)
                    self.assertEqual(item["pixels"], sum(s["changed"] for s in slots))
                    error = sum(s[f"abs{mode}"] for s in slots)
                    severe = sum(s[f"large{mode}"] for s in slots)
                    self.assertAlmostEqual(item["rgb"], error/(3*pixels))
                    self.assertAlmostEqual(item["b64"], 100*severe/pixels)
                    if changed:
                        mean = (item["left"]+2*item["middle"]+item["right"])/4
                        self.assertAlmostEqual(mean, item["qmean"], delta=0.0001)
                        self.assertLessEqual(item["qmin"], item["qmean"])
                        self.assertGreaterEqual(item["worst32"], item["mean32"])
                    else:
                        self.assertEqual(item["qmean"], "")


class GridTests(TestCase):
    def test_jump_bins_and_patch_windows(self):
        h, w = 40, 80
        ref = np.zeros((5, h, w, 3), dtype=np.uint8)
        out = ref.copy()
        ref[1:4, 8:, :48] = 255
        out[1:4, 8:, 48:] = 255
        out[1, :, 16, 1] = 255
        out[3, 1, 32, 2] = 201
        q = quality.grid_metrics(ref, out, 4)
        d = out.astype(np.int64)-ref
        y = d[..., 0]+d[..., 2]+2*d[..., 1]
        self.assertEqual(q["temporal"], int(np.square(y[1:]-y[:-1]).sum()))
        expected = [0]*32
        for i in range(1, h):
            expected[i % 32] += int(np.square(y[:, i]-y[:, i-1]).sum())
        for j in range(1, w):
            expected[j % 32] += int(np.square(y[:, :, j]-y[:, :, j-1]).sum())
        self.assertEqual([q[f"grid{i}"] for i in range(32)], expected)
        self.assertGreater(expected[16], expected[0])
        self.assertEqual(q["patch_abs"], 255*3*32*32)
        self.assertEqual((q["patch_t"], q["patch_x"], q["patch_y"]), (1, 32, 8))

    def test_reset_at_real_and_partial_last_group(self):
        ref = np.zeros((6, 32, 32, 3), dtype=np.uint8)
        out = ref.copy()
        out[[2, 4, 5]] = 255
        q = quality.grid_metrics(ref, out, 3)
        self.assertEqual(q["temporal"], 3*32*32*(4*255)**2)
        self.assertEqual(q["patch_t"], 2)
        self.assertTrue(all(q[f"grid{i}"] == 0 for i in range(32)))
        out[3, 0, 0, 0] = 1
        with self.assertRaisesRegex(ValueError, "real frames"):
            quality.grid_metrics(ref, out, 3)

    def test_aligned_last_column_and_large_energy(self):
        ref = np.zeros((3, 720, 1280, 3), dtype=np.uint8)
        out = ref.copy()
        out[1, :, 1::2] = 255
        ref[1, :, ::2] = 255
        q = quality.grid_metrics(ref, out, 2)
        self.assertEqual(q["grid0"], 39*720*(8*255)**2)
        self.assertEqual(q["grid31"], 40*720*(8*255)**2)
        self.assertEqual(q["temporal"], 2*720*1280*(4*255)**2)

    def test_far_edge_maximum(self):
        ref = np.zeros((3, 56, 72, 3), dtype=np.uint8)
        out = ref.copy()
        out[1, -32:, -32:, 0] = 33
        q = quality.grid_metrics(ref, out, 2)
        self.assertEqual(q["patch_abs"], 33*32*32)
        self.assertEqual((q["patch_x"], q["patch_y"]), (40, 24))

    def test_grid_is_optional(self):
        src = np.zeros((3, 32, 32, 4), dtype=np.uint8)
        rows = [dict(frame=0, gap=2, phase=1, abs65=0, abs66=0, large65=0, large66=0, changed=0)]
        with patch.object(quality, "render", return_value=src[1:2, None]):
            args = (src, None, 66, 2, 3, rows)
            before = list(quality.replay(*args))
            after = list(quality.replay(*args, grid=True))
        for a, b in zip(before, after):
            self.assertNotIn("patch_t", a)
            self.assertEqual(a, {k: b[k] for k in a})
            self.assertEqual((b["patch_t"], b["patch_mae"], b["temporal_rms"]), (1, 0, 0))

    def test_published_grid_sums(self):
        root = Path(__file__).resolve().parents[1] / "docs/progress/grid"
        data = json.loads((root/"measurements.json").read_text(encoding="utf-8"))
        count = 0
        for run in data["scores"].values():
            rows = run["frames_scored"]
            count += len(rows)
            self.assertEqual(len(rows), run["comparisons"][-1]["images"])
            for side, result in enumerate(run["results"]):
                raw = quality.grid_summary(result, 720, 1280, run["frames"], run["gap"])
                # The square root can differ by a final bit between math libraries.
                np.testing.assert_allclose(raw["grid_rms"], result["grid_rms"], rtol=1e-14)
                self.assertAlmostEqual(raw["temporal_rms"], result["temporal_rms"], places=12)
                self.assertEqual(raw["patch_mae"], result["patch_mae"])
                self.assertEqual(result["rgb"], sum(r["abs"][side] for r in rows)/(len(rows)*720*1280*3))
                self.assertEqual(result["pixels"], sum(r["changed"] for r in rows))
                self.assertIn(result["patch_t"], [r["frame"] for r in rows])
        self.assertEqual(count, 86)

    def test_normalization(self):
        ref = np.zeros((3, 32, 32, 3), dtype=np.uint8)
        rgb = ref.copy()
        rgb[1, :, 1::2] = 10
        res = quality.grid_summary(quality.grid_metrics(ref, rgb, 2), 32, 32, 3, 2)
        self.assertIsNone(res["grid_rms"][0])
        self.assertTrue(np.allclose(res["grid_rms"][1:], np.sqrt(50)))
        self.assertAlmostEqual(res["temporal_rms"], np.sqrt(50))
        self.assertEqual(res["patch_mae"], 5)


if __name__ == "__main__":
    import unittest
    unittest.main()
