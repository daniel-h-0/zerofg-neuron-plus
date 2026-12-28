"""Probe subtraction must preserve source positions, amplitude and reference masks."""

import importlib.util
import os
import subprocess
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


class TestNoiseResponse(unittest.TestCase):
    def test_stored_measurements(self):
        import json
        import math

        evidence = ROOT / "measurements/evidence/spatial/noise-28.json"
        data = json.loads(evidence.read_bytes())
        self.assertEqual(data["count"], 1728)
        self.assertEqual(data["stride"], 1)
        self.assertEqual(data["seed"], 283193)
        self.assertEqual(data["pixels"][0], 1728 * 42**2)
        self.assertEqual(data["regions"], ["all", "quiet", "busy"])
        self.assertEqual(
            data["probes"], ["grain", "checker", "stripes", "broad", "fine"]
        )
        self.assertEqual(set(data["shutters"]), {"center", "area"})
        controls = json.loads(evidence.with_name("scale-pan-27.json").read_bytes())
        for key in ("weights", "validation"):
            self.assertEqual(data[key], controls[key])
        sources = set()
        for records in data["shutters"].values():
            self.assertEqual(len(records), 9)
            for row in records:
                self.assertRegex(row["source"], r"^[0-9a-f]{64}$")
                sources.add(row["source"])
                expected = {"zero", "gpu", "npu"}
                if row["size"] in ([64, 64], [48, 48]):
                    expected.add("full")
                self.assertEqual(set(row["energy"]), expected)
                for regions in row["energy"].values():
                    self.assertEqual(len(regions), 3)
                    for table in regions:
                        self.assertEqual(len(table), 5)
                        for i, (out, high, ref, dot, err) in enumerate(table):
                            self.assertTrue(
                                all(
                                    math.isfinite(x) and x >= 0
                                    for x in (out, high, ref, err)
                                )
                            )
                            self.assertEqual(ref == 0, i < 3)
                            self.assertLess(abs(out - 2 * dot + ref - err), 0.000005)
        self.assertEqual(len(sources), 18)

    @unittest.skipUnless(
        importlib.util.find_spec("torch") and importlib.util.find_spec("numpy"),
        "requires the ZeroSR training environment",
    )
    def test_probes_and_response(self):
        main = r"""
import math
import noise_response as s
from noise_response import pan, np, torch
torch.set_num_threads(1)
torch.manual_seed(22891)
raw = torch.randint(0, 256, (3, 192, 192), dtype=torch.uint8)
raw[0] = 0
raw[2] = 255
ids = [7,13,96]
mask = s.regions(raw)
assert mask.shape == (3,3,42,42)
assert torch.all(mask[:,0]==1) and torch.all(mask[[0,2],1]==1)
assert torch.all(mask[[0,2],2]==0) and mask[1,2].sum()>0
assert not (mask[:,1]*mask[:,2]).any()
for w,h in [(64,64),(48,48),(47,48),(96,64),(94,94)]:
    low,expected = s.probes(ids[0],w,h)
    assert low.shape == (5,h,w) and low.dtype == np.int8
    assert (np.abs(low[:3])==2).all() and np.abs(low).max()<=3
    assert (low[1,1:]==-low[1,:-1]).all() and (low[1,:,1:]==-low[1,:,:-1]).all()
    assert (low[2,1:]==low[2,:-1]).all() != (low[2,:,1:]==low[2,:,:-1]).all()
    # Check three positions against direct integration on a dense output lattice.
    g = np.random.default_rng([s.SEED,ids[0]])
    phi, theta = g.random(), g.random() * math.pi
    sub = (np.arange(320)+.5)/320
    for i,freq in enumerate((.23,.41)):
        for col,row in [(0,2),(11,21),(45,45)]:
            x = (25+col+sub[None,:]) * w/96
            y = (25+row+sub[:,None]) * h/96
            at = math.cos(theta)*x + math.sin(theta)*y
            ref = np.cos((phi + freq*at)*2*math.pi).mean()*math.sqrt(8)
            np.testing.assert_allclose(ref,expected[i,row,col],atol=.000024)
    footprints = pan.chart(w,h,False,"cpu")
    source,x,y,ref = s.prepare(raw,footprints,ids)
    src = (source*255).round().long().view(3,6,h,w)
    assert torch.equal(source*255,(source*255).round())
    assert torch.all((src>=0)&(src<=255))
    assert (src[0,0]==3).all() and (src[2,0]==252).all()
    np.testing.assert_array_equal((src[0,1:]-src[0,:1]).numpy(),low)
    assert torch.equal(x,x[:1].expand_as(x)) and torch.equal(y,y[:1].expand_as(y))
    part = s.prepare(raw[1:],footprints,ids[1:])
    for whole,batch in zip((source,x,y,ref),part):
        assert torch.equal(whole[-len(batch):],batch)
    if w==h and w in (48,64):
        full,_ = pan.v.legacy(192//w,"cpu")
        actual = s.full_display(source,full)
        oracle = pan.specialist(source,full)[:,0]
        torch.testing.assert_close(actual[::3],oracle,rtol=0,atol=0)
images = torch.zeros(3,6,46,46)
images[:,0] = 97.
images[:,1:] = images[:,:1]
images[:,1] += 2.
images[:,2] += torch.tensor([1.,-1.]*23)
images[:,4:] += ref
r = s.totals(images,ref,mask) / mask.double().sum((0,2,3))[:,None,None]
for q in r.numpy():
    np.testing.assert_allclose(q[0],[4,0,0,0,4])
    np.testing.assert_allclose(q[1],[1,1,0,0,1])
    assert (q[2]==0).all()
    for z in q[3:]:
        assert s.values(z)[3]<.00001
        assert abs(s.values(z)[2]-100.)<.001
# A partial run, corrupt energy or different source bytes must never qualify.
import copy
base = r.numpy().tolist()
def fixture():
    tables = {}
    for name in ("center", "area"):
        entries = tables[name] = []
        for shape in s.SHAPES:
            methods = ["zero", "gpu", "npu"]
            if shape in ((64,64),(48,48)):
                methods.append("full")
            entries.append(dict(size=shape, source="a"*64, energy={k:copy.deepcopy(base) for k in methods}))
    return dict(validation=pan.v.sintel.SPLITS["val"][3], seed=s.SEED, count=3, stride=576,
                regions=s.REGIONS, probes=s.PROBES, fields=s.VALUES, pixels=[3*42*42,70,120],
                weights={k:"b"*64 for k in ("gpu","npu","full64","full48")}, shutters=tables)
d = fixture()
np.testing.assert_array_equal(s.compare(d,d), [0.]*4)
for field in ("bytes", "count", "size", "weights", "region", "route", "term", "ref"):
    e = fixture()
    row = e["shutters"]["area"][1]
    if field=="bytes":row["source"]="c"*64
    if field=="count":e["count"]-=1
    if field=="size":e["shutters"]["center"].pop()
    if field=="weights":e["weights"]["npu"]="d"*64
    if field=="region":e["pixels"][1]=e["pixels"][0]
    if field=="route":del row["energy"]["full"]
    if field=="term":row["energy"]["gpu"][0][0][4]+=1
    if field=="ref":row["energy"]["npu"][1][4][2]+=1
    try:
        s.compare(e,d)
        raise AssertionError(field)
    except ValueError:pass
assert not torch.cuda.is_initialized()
"""
        subprocess.run(
            [sys.executable, "-E", "-B", "-c", main],
            env={**os.environ, "CUDA_VISIBLE_DEVICES": ""},
            cwd=ROOT / "spatial",
            check=True,
            timeout=70,
        )


if __name__ == "__main__":
    unittest.main()
