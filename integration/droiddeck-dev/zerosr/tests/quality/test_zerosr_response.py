"""Check the sinusoidal source model, phase separation and recorded energy budget."""

import hashlib
import importlib.util
import itertools
import json
import os
import math
import subprocess
import sys
import unittest
from pathlib import Path
from statistics import fmean

ZERO = Path(__file__).resolve().parents[2]
RECORD = ZERO / "measurements/evidence/spatial/response-27.json"


def digest(file):
    return hashlib.sha256(file.read_bytes()).hexdigest()


class Response(unittest.TestCase):
    def test_reported_values(self):
        table = json.loads(RECORD.read_bytes())
        text = (ZERO / "measurements/LUMA.md").read_text(encoding="utf-8")
        for width, scale in (("48", "1.5×"), ("36", "2×")):
            for label, lo, hi in (("Broad", 0.0, 0.25), ("Fine", 0.25, 0.5)):
                indices = [
                    j
                    for j, (rate, peak, source) in enumerate(table["conditions"])
                    if lo <= rate < hi and peak == 88 and source == 0
                ]
                values = [scale, label]
                for column in (0, 2, 3, 4):
                    cell = []
                    for name in ("full", "gpu", "npu"):
                        rows = table["results"][width]["rows"][name]
                        x = fmean(rows[i][column] for i in indices)
                        cell.append(f"{100 * (math.sqrt(x) if column else x):.1f}")
                    values.append(" / ".join(cell))
                self.assertIn("| " + " | ".join(values) + " |", text)

    @unittest.skipUnless(
        importlib.util.find_spec("torch") and importlib.util.find_spec("numpy"),
        "requires the ZeroSR training environment",
    )
    def test_independent_signals(self):
        # Isolate the two generations of training imports from the suite.
        program = r"""
import math, torch
import response as r
torch.set_num_threads(1)
spec = [(0.25, 50., 0., 1, 0), (0.25, 50., 1., 1, 0)]
x, c, s, a = r.fields(spec, 48)
point = torch.tensor([127.5+50.*math.cos(2*math.pi*(.25*i+.21837/12))for i in range(48)])
assert torch.equal(x[0,17],point.round().byte())
assert torch.equal(x[0,0],x[0,-1])
assert x[0].max()>x[12].max()
assert torch.equal(c[0],c[1]) and torch.equal(a[0],a[1])
assert abs(a[0].item()-50.*math.sin(math.pi/6)/(math.pi/6))<1e-10
def check(y, expected):
    frame=torch.zeros(2,12,72,72,dtype=torch.float64)
    frame[:,:,12:-12,12:-12]=(127.5+a*y)/255.
    out=r.statistics(frame,c,s,a)
    torch.testing.assert_close(out,out.new_tensor([expected]*2),rtol=0.,atol=1.e-10)
check(c,(1.,0.,0.,0.,0.,1.))
check(0.*c,(0.,1.,0.,0.,1.,0.))
check(1.25*c,(1.25,.0625,0.,0.,.0625,1.5625))
check(s,(0.,2.,0.,0.,2.,1.))
# Alternate the gain of the same tone on adjacent columns.
sign=(torch.arange(48)%2)*2-1
check(c*(1+.25*sign),(1.,0.,.0625,0.,.0625,1.0625))
# An unstructured-in-space second harmonic is outside the primary phase pair.
check(c+.5*(c.square()-s.square()),(1.,0.,0.,.25,.25,1.25))
"""
        subprocess.run(
            [sys.executable, "-E", "-B", "-c", program],
            cwd=ZERO / "spatial",
            check=True,
            timeout=75,
        )

    def test_frozen_sweep(self):
        table = json.loads(RECORD.read_bytes())
        self.assertEqual((table["size"], table["edge"], table["phases"]), (72, 12, 12))
        self.assertEqual(
            table["directions"], [[1, 0], [0, 1], [1, 0.5], [0.5, -1], [1, 1], [1, -1]]
        )
        self.assertEqual(table["sources"], ["point", "area"])
        conditions = list(
            itertools.product(
                [0.09, 0.16, 0.243, 0.303, 0.379, 0.425, 0.482, 0.547, 0.602, 0.683],
                [4, 22, 88],
                range(2),
            )
        )
        self.assertEqual(list(map(tuple, table["conditions"])), conditions)
        self.assertEqual(
            table["fields"],
            ["gain", "mismatch", "variation", "remaining", "error", "output"],
        )
        anchor = json.loads(RECORD.with_name("matched-luma-27.json").read_bytes())
        ref = anchor["scales"]["3"]["weights"]
        self.assertEqual(table["weights"], {k: ref[k] for k in ("gpu", "npu")})
        blocks = table["results"]
        self.assertEqual(sorted(blocks), ["35", "36", "37", "47", "48", "49"])
        self.assertEqual(len({b["input"] for b in blocks.values()}), 6)
        for width, block in blocks.items():
            names = {"gpu", "npu", "zero"}
            self.assertRegex(block["input"], "^[a-f0-9]{64}$")
            if width in ("36", "48"):
                names.add("full")
                side = "4" if width == "36" else "3"
                file = (
                    Path(os.environ.get("ZEROSR_ROOT", ZERO.parents[3] / "ZeroSR"))
                    / "networks"
                    / ("Grid20.g20" if width == "36" else "Grid15.g15")
                )
                self.assertEqual(digest(file), block["specialist"])
                self.assertEqual(
                    block["specialist"], anchor["scales"][side]["weights"]["full"]
                )
            else:
                self.assertNotIn("specialist", block)
            self.assertEqual(set(block["rows"]), names)
            for name, rows in block["rows"].items():
                with self.subTest(width=width, model=name):
                    self.assertEqual(len(rows), len(conditions))
                    for gain, miss, variation, remain, error, output in rows:
                        self.assertTrue(math.isfinite(gain))
                        self.assertGreaterEqual(miss + 1.0e-9, (gain - 1) ** 2)
                        self.assertTrue(
                            all(
                                math.isfinite(n) and n >= 0
                                for n in (miss, variation, remain, error, output)
                            )
                        )
                        self.assertAlmostEqual(
                            miss + variation + remain, error, places=8
                        )
                        self.assertAlmostEqual(output + 1 - 2 * gain, error, places=8)


if __name__ == "__main__":
    unittest.main()
