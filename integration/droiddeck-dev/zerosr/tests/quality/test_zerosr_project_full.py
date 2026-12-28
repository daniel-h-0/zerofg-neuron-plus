"""Check the specialist head, the continuous basis, and the per-sheet ledger."""

import hashlib
import importlib.util
import json
import math
import subprocess
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CONTROL = ROOT / "measurements/evidence/spatial/matched-luma-27.json"
LEDGER = CONTROL.with_name("project-full-27.json")


class FullProjection(unittest.TestCase):
    @unittest.skipUnless(
        importlib.util.find_spec("torch") and importlib.util.find_spec("numpy"),
        "requires the ZeroSR training environment",
    )
    def test_head_positions_and_shared_basis(self):
        # Run in isolation to keep the original training imports out of the suite.
        main = r"""
import itertools
import torch
from torch.nn import functional as F
import project_full as p

torch.set_num_threads(1)
torch.manual_seed(8376)
for side in (3,4):
    net,_=p.bench.legacy(side,"cpu")
    x=torch.rand(3,48,48)
    field=p.dense(net,x)
    fit=p.Projection(side,x.shape[-1],"cpu")
    y,pos=fit.aligned(field)
    original=p.matched.split_full(net,x)[1]
    torch.testing.assert_close(y,original[:,pos,pos],atol=2.e-6,rtol=.002)
    if side==3:
        # Shifting the source image by one input texel reaches the
        # other three sampling alignments on the interleaved grid.
        j=torch.arange(16,48)
        for row,col in itertools.product((0,1),repeat=2):
            source=F.pad(x[:,None,row:,col:],(0,col,0,row),"replicate")[:,0]
            expected=p.matched.split_full(net,source)[1]
            v,u=(2*j+3*shift-4 for shift in (row,col))
            torch.testing.assert_close(field[:,v[:,None],u],expected[:,j[:,None],j],rtol=.002,atol=2.e-6)

    # Use the shipped interpolator and taper as independent controls.
    m=fit.phases
    n=fit.cells
    coords=(torch.arange(n*m)+.5)/m
    coords=coords.expand(len(x),-1)
    data=torch.randint(-127,128,(3,4,n+1,n+1)).float()
    nodes=F.pixel_shuffle(data,2)[:,0,:-1,:-1]*fit.step
    z=p.bench.knots.taper(data*float(p.bench.export.RANGE)/127.,fit.q,fit.q)
    direct=p.bench.knots.interpolate(z,coords,coords)
    torch.testing.assert_close(fit.quantize(nodes),nodes,rtol=0.,atol=0.)
    torch.testing.assert_close(fit.reconstruct(nodes),direct,atol=4.e-6,rtol=4.e-5)
    if side==3:
        torch.testing.assert_close(fit.fit(fit.reconstruct(nodes)),nodes,rtol=.00002,atol=1.e-6)
    clamped=fit.quantize(torch.tensor([-1.,1.])[:,None,None].expand_as(nodes[:2]))
    torch.testing.assert_close(clamped[0],-127.*fit.step)
    torch.testing.assert_close(clamped[1],127.*fit.step)
"""
        subprocess.run(
            [sys.executable, "-E", "-B", "-c", main],
            cwd=ROOT / "spatial",
            check=True,
            timeout=75,
        )

    def test_per_image_fit(self):
        parent = json.loads(CONTROL.read_bytes())
        root = json.loads(LEDGER.read_bytes())
        self.assertEqual(
            root["parent"], hashlib.sha256(CONTROL.read_bytes()).hexdigest()
        )
        self.assertEqual(
            root["validation"],
            "b45a0445bb5957b18c83a88fadc036d2726aefb921f684dd203f2ac6b916e05f",
        )
        self.assertEqual(
            root["residual_fields"],
            ["full", "rounding", "projection", "projected_rounding"],
        )
        self.assertEqual(set(root["scales"]), {"3", "4"})
        for side, control in parent["scales"].items():
            data = root["scales"][side]
            self.assertEqual(data["full"], control["weights"]["full"])
            self.assertEqual(data["ridge"], 0.0 if side == "3" else 0.001)
            self.assertEqual(
                set(data["rows"]), {"full_float", "fit_float", "full_byte", "fit_byte"}
            )
            self.assertEqual(data["rows"].keys(), data["sums"].keys())
            self.assertEqual(len(data["residual2"]), 4)
            for i, condition in enumerate(parent["samples"]):
                for tag, rows in data["rows"].items():
                    with self.subTest(scale=side, exposure=condition, model=tag):
                        self.assertEqual(len(rows), 4)
                        sums = data["sums"][tag][i]
                        self.assertEqual(len(sums), 9)
                        mse = math.fsum(s[0] for s in sums) / (
                            9 * parent["pixels_per_sheet"]
                        )
                        self.assertAlmostEqual(
                            rows[i][0], -10 * math.log10(mse), places=7
                        )
                        if tag.startswith("full"):
                            self.assertAlmostEqual(
                                rows[i][0], control["rows"][tag][i][0], places=4
                            )
                groups = data["residual2"][i]
                self.assertEqual(len(groups), 9)
                self.assertTrue(
                    all(
                        len(x) == 4 and all(math.isfinite(n) and n > 0 for n in x)
                        for x in groups
                    )
                )
                rms = 255 * math.sqrt(
                    math.fsum(x[-1] for x in groups) / (9 * parent["pixels_per_sheet"])
                )
                self.assertLess(rms, 0.311)
                actual = data["rows"]["fit_byte"][i][0]
                anchor = data["rows"]["full_byte"][i][0]
                self.assertLess(abs(actual - anchor), 0.003)
                scale = "1.5×" if side == "3" else "2×"
                self.assertIn(
                    f"| {scale} | {condition.capitalize()} | "
                    f"{anchor:.4f} | {actual:.4f} | {rms:.3f} |",
                    (ROOT / "measurements/LUMA.md").read_text(encoding="utf-8"),
                )
                for a, b in zip(
                    data["sums"]["fit_byte"][i],
                    data["sums"]["full_byte"][i],
                    strict=True,
                ):
                    self.assertLess(abs(10 * math.log10(a[0] / b[0])), 0.015)


if __name__ == "__main__":
    unittest.main()
