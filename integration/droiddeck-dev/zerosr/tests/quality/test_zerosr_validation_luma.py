"""Keep Full's original eight luma cells and both header-backed comparisons auditable."""

import hashlib
import importlib.util
import json
import math
import os
import subprocess
import sys
import unittest
from pathlib import Path
from statistics import mean

ROOT = Path(__file__).resolve().parents[2]
ORIGINAL = Path(os.environ.get("ZEROSR_ROOT", ROOT.parents[3] / "ZeroSR")) / "networks"
RESULT = ROOT / "measurements/evidence/spatial/validation-27.json"


class FullValidation(unittest.TestCase):
    @unittest.skipUnless(
        importlib.util.find_spec("torch") and importlib.util.find_spec("numpy"),
        "requires the ZeroSR training environment",
    )
    def test_trial_and_zero_prediction_match_rgb_display(self):
        program = r"""
import matched_luma as m
import torch

torch.set_num_threads(1)
torch.manual_seed(7347)
v = m.bench
control = {"gpu": "a", "npu": "b", "full": "c"}
trial = dict(control, trial_gpu="d", trial_npu="e")
m.compare_weights(control, control)
m.compare_weights(trial, control)
for wrong in (dict(trial, gpu="z"), dict(trial, trial_gpu="a"), dict(control, trial_npu="e")):
    try:
        m.compare_weights(wrong, control)
    except ValueError:
        continue
    raise AssertionError("wrong or missing control accepted")
models = {k:v.current("cpu",k=="npu") for k in ("gpu","npu")}
# Use identical tensors under both names to test the quantization route.
models.update({"trial_gpu":models["gpu"],"trial_npu":models["npu"]})
for side in (3,4):
    full = v.legacy(side,"cpu")[0]
    width = 192//side
    low = torch.rand(3,width,width)
    low[0] = .4 + .004 * low[0]
    low[1] = .53 + .055 * low[1]
    q = torch.tensor(2./side)
    coord = (torch.arange(96)+.5)*q-.5
    axis = coord.expand(len(low),-1)
    scene = low[:,None].expand(-1,3,-1,-1)
    with torch.inference_mode():
        data = dict(m.predict(low,q,coord,full,models,sweep=True))
        assert (data["disabled"][0]-data["zero"][0]).abs().max() > .0001
        for role in ("gpu","npu"):
            spans = v.distill.NPU5_SPANS if role=="npu" else None
            raw = v.distill.correction(models[role][0],low,axis,axis,q,q,q*0,spans)
            for pct in (0,50,75,100,125):
                tag = role if pct==100 else f"{role}_{pct}"
                if pct==0:
                    tag = "disabled"
                else:
                    torch.testing.assert_close(data["trial_"+tag],data[tag],rtol=0,atol=0)
                out = v.knots.rgb(scene,axis,axis,raw*(pct/100),area=float(q*q),strength=pct/100)
                torch.testing.assert_close(data[tag],out[:,0].clamp(0,1),rtol=0,atol=1e-6)
            neutral = v.knots.rgb(scene,axis,axis,raw*0,area=float(q*q))
            torch.testing.assert_close(data["zero"],neutral[:,0].clamp(0,1),rtol=0,atol=1e-6)
"""
        subprocess.run(
            [sys.executable, "-c", program],
            cwd=ROOT / "spatial",
            env={**os.environ, "CUDA_VISIBLE_DEVICES": "", "PYTHONPATH": ""},
            check=True,
        )

    def test_sources_and_scores(self):
        result = json.loads(RESULT.read_bytes())
        self.assertEqual(
            result["validation"],
            "b45a0445bb5957b18c83a88fadc036d2726aefb921f684dd203f2ac6b916e05f",
        )
        self.assertEqual(result["samples"], ["center", "blend", "area", "bicubic"])
        self.assertEqual(
            result["fields"], ["psnr", "mae", "edge_mae", "contrast", "other", "fine"]
        )
        self.assertEqual(set(result["scales"]), {"3", "4"})
        for key, block in result["scales"].items():
            with self.subTest(key=key):
                files = {
                    "full": ORIGINAL / ("Grid20.g20" if key == "4" else "Grid15.g15"),
                    "gpu": ROOT / "compositor/zsr_weights.h",
                    "npu": ROOT / "npu_sr/knot_weights.h",
                }
                self.assertEqual(
                    block["weights"],
                    {
                        k: hashlib.sha256(f.read_bytes()).hexdigest()
                        for k, f in files.items()
                    },
                )
                rows = block["rows"]
                self.assertEqual(rows.keys(), files.keys())
                for values in rows.values():
                    self.assertEqual(len(values), 4)
                    for row in values:
                        self.assertEqual(len(row), 6)
                        self.assertTrue(all(math.isfinite(x) and x > 0 for x in row))
                        psnr, error, edge, projection, other, fine = row
                        self.assertLess(error, 255 * 10 ** (-psnr / 20))
                        self.assertLess(error, edge)
                        self.assertLess(projection, 1)
                        self.assertLess(other, fine)

    def test_ramp_filter_at_identical_weights(self):
        prior = json.loads(RESULT.read_bytes())
        path = RESULT.with_name("validation-ramp-27.json")
        new = json.loads(path.read_bytes())
        self.assertEqual(new["filter"], "ramp")
        for key in ("samples", "fields", "validation"):
            self.assertEqual(new[key], prior[key])
        self.assertEqual(new["scales"].keys(), prior["scales"].keys())
        for key, before in prior["scales"].items():
            after = new["scales"][key]
            self.assertEqual(before["weights"], after["weights"])
            self.assertEqual(before["rows"]["full"], after["rows"]["full"])
            for route in ("gpu", "npu"):
                for a, b in zip(
                    before["rows"][route], after["rows"][route], strict=True
                ):
                    self.assertLess(abs(a[0] - b[0]), 0.0001)
                    for u, v in zip(a, b, strict=True):
                        self.assertLess(abs(u - v), 0.0004)

    def test_conclusions(self):
        scales = json.loads(RESULT.read_bytes())["scales"]
        for key, full, gaps, aligned in [
            (
                "4",
                [30.4585, 31.6524, 32.0685, 31.8774],
                [0.239, 0.129],
                [17.4, 14.5, 15.0],
            ),
            (
                "3",
                [30.7632, 32.9535, 33.9772, 33.9864],
                [0.256, 0.127],
                [37.0, 33.3, 34.2],
            ),
        ]:
            rows = scales[key]["rows"]
            baseline = rows["full"]
            self.assertEqual([round(r[0], 4) for r in baseline], full)
            self.assertEqual(
                [
                    round(100 * mean(r[3] for r in rows[k]), 1)
                    for k in ("full", "gpu", "npu")
                ],
                aligned,
            )
            for i, k in enumerate(("gpu", "npu")):
                pairs = list(zip(baseline, rows[k], strict=True))
                diff = [a[0] - b[0] for a, b in pairs]
                self.assertEqual(round(mean(diff), 3), gaps[i])
                self.assertEqual(max(diff), diff[2])
                self.assertEqual(
                    [j for j, x in enumerate(diff) if x < 0],
                    [0] if (key, k) == ("4", "npu") else [],
                )
                self.assertTrue(all(a[5] < b[5] for a, b in pairs))
                self.assertGreater(mean(a[4] - b[4] for a, b in pairs), 0)
        center = scales["4"]["rows"]
        self.assertGreater(center["npu"][0][2], center["full"][0][2])

    def test_matched_reconstruction(self):
        parent = RESULT.with_name("validation-ramp-27.json")
        baseline = json.loads(parent.read_bytes())
        ledger = json.loads(RESULT.with_name("matched-luma-27.json").read_bytes())
        self.assertEqual(
            ledger["parent"], hashlib.sha256(parent.read_bytes()).hexdigest()
        )
        for field in ("samples", "fields"):
            self.assertEqual(ledger[field], baseline[field])
        self.assertEqual(
            ledger["totals"],
            ["error2", "abs", "edge_abs", "edges", "truth2", "dot", "prediction2"],
        )
        self.assertEqual(ledger["pixels_per_sheet"], 192 * 84**2)
        n = 9 * ledger["pixels_per_sheet"]
        self.assertEqual(ledger["scales"].keys(), baseline["scales"].keys())
        paired = {"zero", "full_byte", "gpu", "npu"}
        routes = paired | {k + "_open" for k in paired} | {"original", "full_float"}
        for side, block in ledger["scales"].items():
            expected = baseline["scales"][side]
            self.assertEqual(block["weights"], expected["weights"])
            rows, sums = block["rows"], block["sums"]
            self.assertEqual(set(rows), routes)
            self.assertEqual(set(sums), routes)
            for key in routes:
                with self.subTest(side=side, route=key):
                    self.assertEqual(len(rows[key]), 4)
                    for channel, (scored, sheets) in enumerate(
                        zip(rows[key], sums[key], strict=True)
                    ):
                        self.assertEqual(len(sheets), 9)
                        totals = [math.fsum(col) for col in zip(*sheets, strict=True)]
                        for v, anchor in zip(
                            sheets, sums["original"][channel], strict=True
                        ):
                            self.assertEqual(v[3:5], anchor[3:5])
                            self.assertTrue(all(math.isfinite(x) for x in v))
                            self.assertLessEqual(v[2], v[1])
                            self.assertLessEqual(v[5] ** 2, v[4] * v[6])
                        e, mae, strong, count, a, b, c = totals
                        recomputed = [
                            -10 * math.log10(e / n),
                            255 * mae / n,
                            255 * strong / count,
                            b / a,
                            255 * math.sqrt((c - b * b / a) / n),
                            255 * math.sqrt((a - 2 * b + c) / n),
                        ]
                        for x, y in zip(scored, recomputed, strict=True):
                            self.assertAlmostEqual(x, y, places=9)
                        if key in ("original", "gpu", "npu"):
                            route = "full" if key == "original" else key
                            for x, y in zip(
                                scored, expected["rows"][route][channel], strict=True
                            ):
                                self.assertAlmostEqual(x, y, delta=0.0003)

    def test_filter_tradeoff_by_sheet(self):
        ledger = json.loads(RESULT.with_name("matched-luma-27.json").read_bytes())
        for side, block in ledger["scales"].items():
            rows, sums = block["rows"], block["sums"]

            def wins(a, b, k, sums=sums):
                return sum(
                    x[0] < y[0] for x, y in zip(sums[a][k], sums[b][k], strict=True)
                )

            self.assertEqual([wins("full_byte", "zero", j) for j in range(4)], [9] * 4)
            for a, b in zip(rows["full_byte"], rows["full_float"], strict=True):
                self.assertLess(abs(a[0] - b[0]), 0.003)
            for k in ("gpu", "npu", "full_byte"):
                self.assertEqual(
                    [wins(k + "_open", k, j) for j in (0, 2, 3)], [0, 9, 9]
                )
            for i, route in enumerate(("gpu", "npu")):
                self.assertEqual(wins("full_byte", route, 0), 9)
                self.assertEqual(
                    wins(route, "zero", 0), 9 if side == "4" else (0, 3)[i]
                )
                differences = [
                    a[0] - b[0]
                    for a, b in zip(rows[route], rows["full_byte"], strict=True)
                ]
                self.assertEqual(
                    round(mean(differences), 3),
                    {"4": (-0.102, 0.008), "3": (-0.154, -0.026)}[side][i],
                )
                self.assertEqual(
                    [x > 0 for x in differences],
                    [False, False, side == "3" or route == "npu", True],
                )


if __name__ == "__main__":
    unittest.main()
