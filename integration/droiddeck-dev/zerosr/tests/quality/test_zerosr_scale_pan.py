"""Check registration at fractional scales and the frozen spatial pan evidence."""

import importlib.util
import json
import math
import os
import subprocess
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
RECORD = ROOT / "measurements/evidence/spatial/scale-pan-27.json"


class TestScalePan(unittest.TestCase):
    @unittest.skipUnless(
        importlib.util.find_spec("torch") and importlib.util.find_spec("numpy"),
        "requires the ZeroSR training environment",
    )
    def test_exposure_registration_and_measurement(self):
        main = r"""
import torch
import scale_pan as s
import matched_luma as m
torch.set_num_threads(1)
torch.manual_seed(133712)
raw = torch.randint(256,(2,192,192),dtype=torch.uint8)

# An independent overlap calculation. Include endpoint extension and
# round the exact numerator once, after integrating both dimensions.
def overlap(n,shift,area):
    x = (2*torch.arange(n)[:,None]+1)*192 + 4*shift*n
    rad = 192 if area else n
    left = 2*n*torch.arange(192)
    right = left+2*n
    right[-1] += 4*n
    return (torch.minimum(right,x+rad)-torch.maximum(left,x-rad)).clamp_min(0)
for w,h in [(27,27),(72,44),(95,71),(96,96),(48,48),(64,64)]:
    for area in (True,False):
        low,x,y = s.samples(raw,s.chart(w,h,area,'cpu'))
        for i,(a,b) in enumerate(s.SHIFTS):
            left,top=overlap(w,a,area),overlap(h,b,area)
            num=top@raw.long()@left.T
            den=top.sum(1)[:,None]*left.sum(1)
            exact=torch.round(num.double()/den.double())
            assert torch.equal((255*low[i::3]).round(),exact)
            axis=torch.arange(s.EDGE,96-s.EDGE)+.5
            torch.testing.assert_close((x[i]+.5)*96/w+a,axis)
            torch.testing.assert_close((y[i]+.5)*96/h+b,axis)
        # The spatial output has to match a grey triplet in the RGB reference.
        if w not in (27,95,96):
            continue
        net,_=s.v.current("cpu",False)
        out=s.render(low,x,y,net)
        qx,qy=low.new_tensor(w/96),low.new_tensor(h/96)
        delta=s.distill.correction(net,low,x,y,qx,qy,qx*0)
        displays=s.render_levels(low,x,y,net,(0,50,75,100,125))
        assert torch.equal(displays[100],out)
        for level,img in displays.items():
            strength=level/100.
            rgb=s.knots.rgb(low[:,None].expand(-1,3,-1,-1),x,y,delta*strength,
                            area=w*h/96**2,strength=strength)
            torch.testing.assert_close(img.flatten(0,1),255*rgb[:,0],rtol=1.e-5,atol=.002)
        if w == h == 96:
            assert all(torch.equal(v,out) for v in displays.values())

# Both paths must quantize the same batch, even for the centered check.
from unittest.mock import patch
for npu in (False,True):
    net,_=s.v.current("cpu",npu)
    with patch.object(s.v,"display",wraps=s.v.display) as reference:
        s.check(raw,net)
        assert reference.call_count == 4
        for call in reference.call_args_list:
            assert len(call.args[1]) == len(call.args[2]) == len(raw)*len(s.SHIFTS)

for side in (3,4):
    full,_=s.v.legacy(side,'cpu')
    width=192//side
    x,_,_=s.samples(raw,s.chart(width,width,False,"cpu"))
    axis=(torch.arange(96)+.5)*(2/side)-.5
    control=dict(m.predict(x,axis.new_tensor(2/side),axis,full,{}))['full_byte']*255.
    result=s.specialist(x,full)
    for i,(a,b) in enumerate(s.SHIFTS):
        z=control[i::3,s.EDGE-b:96-s.EDGE-b,s.EDGE-a:96-s.EDGE-a]
        torch.testing.assert_close(result[:,i],z,rtol=.0001,atol=.001)

ref=raw[:,:46,:46].float()
still=ref[:,None].expand(-1,3,-1,-1)
z=s.row(still,ref,still-2.)
assert (z[:,0:4]==0).all() and (z[:,5]==4.).all()
z=s.row(still+ref.new_tensor([0.,3.,-4.])[None,:,None,None],ref,None)
torch.testing.assert_close(z[:,0],torch.full_like(z[:,0],25./3.))
torch.testing.assert_close(z[:,1],torch.full_like(z[:,1],12.5))
assert (z[:,2:4]==0).all()
# Include a short last batch. The preceding size has to come from the
# same crop, route and strength. The unequal shape has no previous size.
raw=torch.cat([raw,raw[:1].flip(-1)])
ref=raw[:,:46,:46].float()
nets={"zero":None,"npu":net}
with torch.inference_mode(), patch.object(s, "SCALE", [(47,47),(48,48),(47,48)]):
    cases=list(s.score_case(raw,ref,nets,{},2,False,"cpu",sweep=True))
    baseline=list(s.score_case(raw,ref,nets,{},2,False,"cpu"))
    for c,b in zip(cases,baseline,strict=True):
        assert c["adjacent"] == (c["width"]==48)
        assert set(c["energy"])=={"zero","disabled","npu","npu_50","npu_75","npu_125"}
        assert all(c["energy"][k]==v for k,v in b["energy"].items())
    for tag,pct,model in [("npu_50",50,net),("npu_125",125,net),("disabled",0,None)]:
        imgs=[]
        for side in (47,48):
            prep=s.chart(side,side,False,"cpu")
            imgs.append(torch.cat([
                s.render_levels(*s.samples(chunk,prep),model,(pct,))[pct]
                for chunk in raw.split(2)
            ]))
        direct=(imgs[1]-imgs[0]).square().double().mean().item()
        assert abs(cases[1]["energy"][tag][-1]-direct) < 1.e-5
assert not torch.cuda.is_initialized()
"""
        subprocess.run(
            [sys.executable, "-E", "-B", "-c", main],
            env={**os.environ, "CUDA_VISIBLE_DEVICES": ""},
            cwd=ROOT / "spatial",
            check=True,
            timeout=70,
        )

    def test_full_pan_ledger(self):
        root = json.loads(RECORD.read_bytes())
        anchor = json.loads(RECORD.with_name("matched-luma-27.json").read_bytes())
        self.assertEqual(root["count"], 1728)
        self.assertEqual(root["stride"], 1)
        self.assertEqual(root["edge"], 25)
        self.assertEqual(root["shifts"], [[0, 0], [1, 0], [0, 1]])
        self.assertEqual(
            root["fields"],
            ["image2", "motion2", "fine2", "fine_residual_ref", "fine_ref2", "resize2"],
        )
        self.assertEqual(
            root["validation"],
            "b45a0445bb5957b18c83a88fadc036d2726aefb921f684dd203f2ac6b916e05f",
        )
        for s in [3, 4]:
            files = anchor["scales"][str(s)]["weights"]
            self.assertEqual(files["full"], root["weights"][f"full{192 // s}"])
            for name in ["gpu", "npu"]:
                self.assertEqual(files[name], root["weights"][name])
        common = set()
        self.assertEqual(set(root["sweeps"]), {"center", "area"})
        widths = [
            24,
            27,
            31,
            32,
            33,
            36,
            40,
            45,
            47,
            48,
            49,
            51,
            55,
            59,
            63,
            64,
            65,
            67,
            72,
            78,
            84,
            91,
            94,
            95,
            96,
        ]
        points = [(i, i) for i in widths] + [
            (96, 48),
            (48, 96),
            (72, 44),
            (44, 72),
            (95, 71),
            (71, 95),
            (64, 63),
            (47, 48),
            (27, 48),
            (65, 96),
        ]
        for name, rows in root["sweeps"].items():
            self.assertEqual([(c["width"], c["height"]) for c in rows], points)
            for c in rows:
                w, h = c["width"], c["height"]
                paired = w == h and w - 1 in widths
                self.assertEqual(c["adjacent"], paired)
                tags = {"zero", "gpu", "npu"}
                special = w == h and w in (48, 64)
                if special:
                    tags.add("full")
                energy = c["energy"]
                self.assertEqual(set(energy), tags)
                for tag, (e, t, hf, cov, truth, r) in energy.items():
                    with self.subTest(source=name, w=w, h=h, route=tag):
                        for v in (e, t, hf, cov, truth):
                            self.assertTrue(math.isfinite(v))
                        common.add(truth)
                        self.assertGreater(truth, 0)
                        self.assertLessEqual(cov * cov, truth * hf + 1.0e-6)
                        if w == h == 96:
                            self.assertEqual((e, t, hf, cov), (0, 0, 0, 0))
                        else:
                            self.assertGreater(min(e, t, hf), 0)
                        if paired and tag != "full":
                            self.assertTrue(math.isfinite(r) and r > 0)
                        else:
                            self.assertIsNone(r)
                if special and name == "center":
                    self.assertLess(
                        energy["full"][0],
                        min(energy[k][0] for k in ("gpu", "npu", "zero")),
                    )
                if special and name == "area":
                    self.assertLess(energy["npu"][0], energy["full"][0])
        self.assertEqual(len(common), 1)
