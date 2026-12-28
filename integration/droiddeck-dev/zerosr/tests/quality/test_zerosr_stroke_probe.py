"""Check the coverage integral, aligned pans and visibility split independently."""

import importlib.util
import json
import os
import subprocess
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
EVIDENCE = ROOT / "measurements/evidence/spatial/strokes-28.json"


class StrokeProbe(unittest.TestCase):
    @unittest.skipUnless(
        importlib.util.find_spec("torch") and importlib.util.find_spec("numpy"),
        "requires the ZeroSR training environment",
    )
    def test_integral_and_registered_motion(self):
        code = r"""
import copy
import json
import math
import os
import sys
import numpy as np
import torch
import stroke_probe as t

torch.set_num_threads(1)

def clipped(d,x,y):
    pts=[(-.5,-.5),(.5,-.5),(.5,.5),(-.5,.5)]
    def f(p):return p[0]*x+p[1]*y+d
    polygon=[]
    for a,b in zip(pts,pts[1:]+pts[:1]):
        u,v=f(a),f(b)
        if u>=0:polygon.append(a)
        if (u>=0)!=(v>=0):
            k=u/(u-v)
            polygon.append((a[0]+k*(b[0]-a[0]),a[1]+k*(b[1]-a[1])))
    return .5*abs(sum(a[0]*b[1]-a[1]*b[0] for a,b in zip(polygon,polygon[1:]+polygon[:1])))

for dx,dy in [(0,0),(1,0),(0,.89),(1,1),(2.13,.4),(.125,3.81)]:
    d=np.r_[np.linspace(-4,4,129),-(dx+dy)/2,(dx-dy)/2,(dx+dy)/2]
    for width in [0,.75,1.75]:
        expected=np.array([clipped(s+width*.5,dx,dy)-(clipped(s-width*.5,dx,dy) if width else 0.) for s in d])
        np.testing.assert_allclose(t.coverage(d,dx,dy,width),expected,atol=2.e-13,rtol=0.)

# At native size the common target agrees with all three registered
# exposures to within half a level. No model or target resampling.
for width in t.WIDTHS:
    low,target,mask=t.observations((96,96,"area",width,128))
    assert low.shape==(192,3,96,96) and mask.shape==target.shape
    assert np.array_equal(low[::2].astype(int)+low[1::2],np.full_like(low[1::2],256,dtype=int))
    p,q=t.z.chart(96,96,True,"cpu")[0][2:]
    out=t.z.render(torch.from_numpy(low).flatten(0,1).float()/255,p.repeat(192,1),q.repeat(192,1),None)
    diff=out.numpy()-target[:,None]
    assert np.max(np.abs(diff))<=.5000000001
    assert torch.equal(out[:,0],out[:,1]) and torch.equal(out[:,0],out[:,2])
    aim=torch.from_numpy(target)
    select=torch.from_numpy(mask)
    exact=aim[:,None].expand(-1,3,-1,-1)
    perfect=t.score(exact,aim,select,128)
    assert torch.count_nonzero(perfect[:,:3])==0
    torch.testing.assert_close(perfect[:,3],perfect[:,4])
    torch.testing.assert_close(perfect[:,3],perfect[:,5])
    offset=exact+aim.new_tensor([0,3,-4])[None,:,None,None]
    error=t.score(offset,aim,select,128)
    size=select.sum((1,2)).double()
    torch.testing.assert_close(error[:,0]/size,torch.full_like(size,25./3))
    torch.testing.assert_close(error[:,1]/size,torch.full_like(size,12.5))

# For an ideal point source the 3/4-pixel line sometimes falls entirely
# between samples. With a box aperture it is still represented.
for kind,wanted in [('direct',108),('area',0)]:
    low,truth,mask=t.observations((48,48,kind,.75,128))
    assert int((np.ptp(low,axis=(-2,-1))==0).sum())==wanted
    assert (np.ptp(truth,axis=(-2,-1))>0).all()

if sys.argv[1]:
    data=json.load(open(sys.argv[1]))
    t.validate(data,data)
    for what in ('order','split','counts','energy','sha','mismatch','reference'):
        sample=copy.deepcopy(data)
        partial=next(r for r in sample['rows'] if r['blank'])
        full=partial["sets"]["all"]
        if what=='order':sample['rows'].reverse()
        if what=='split':del partial["sets"]["missing"]
        if what=='counts':partial["sets"]["present"]["patches"]+=1
        if what=='energy':partial["sets"]["missing"]["sums"]["gpu"][2]+=1
        if what=='sha':partial["data"]="bad"
        if what=='mismatch':full["sums"]["npu"][4]=1e12
        if what=='reference':sample["rows"][0]["sets"]["all"]["sums"]["gpu"][0]*=2
        try:t.validate(sample,data)
        except ValueError:pass
        else:raise AssertionError("bad ledger accepted "+what)

assert not torch.cuda.is_initialized()
"""
        subprocess.run(
            [sys.executable, "-E", "-B", "-c", code, str(EVIDENCE)],
            env={**os.environ, "CUDA_VISIBLE_DEVICES": ""},
            cwd=ROOT / "spatial",
            timeout=90,
            check=True,
        )

    def test_frozen_collection(self):
        data = json.loads(EVIDENCE.read_bytes())
        self.assertEqual(len(data["rows"]), 144)
        self.assertEqual(data["count"], 192)
        self.assertEqual(len(data["directions"]), 12)
        self.assertEqual(set(data["weights"]), {"gpu", "npu", "full64", "full48"})
        self.assertEqual(len({tuple(row["case"]) for row in data["rows"]}), 144)
        for row in data["rows"]:
            w, h, kind, line, peak = row["case"]
            self.assertIn(kind, ("area", "direct"))
            self.assertIn(line, (0.0, 0.75, 1.75))
            self.assertIn(peak, (8, 128))
            if kind == "area" or not line:
                self.assertEqual(row["blank"], 0)
            scores = row["sets"]["all"]["sums"]
            expected = {"gpu", "npu", "zero"}
            if w == h and w in (48, 64):
                expected.add("full")
            self.assertEqual(set(scores), expected)
            self.assertGreater(scores["zero"][5], 0.0)
            self.assertEqual(len({v[5] for v in scores.values()}), 1)
