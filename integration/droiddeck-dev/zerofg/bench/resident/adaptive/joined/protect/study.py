"""NPU candidate selection on the host. The detector receives no references or masks."""
import argparse
import ctypes
import hashlib
import json
from pathlib import Path
import sys
from time import perf_counter

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from replay import (H, W, Trial, RGSS, analytic_regions, analytic_targets, check,
                    interpolate, ledger, overlays, paint, positions, sha, world)
sys.path.insert(0, str(HERE.parents[3]/"hardware"))
import hud

WEIGHTS = "d2f8a8f759757adc25c7cb26e91e6191e44cbd858e04b632a43140e86ff39bd6"


def expand(x, axis):
    pos = (np.arange(x.shape[axis]*4, dtype="f")+.5)/4-.5
    i = np.floor(pos).astype(int)
    f = np.expand_dims((pos-i).astype("f"), 1-axis)
    return x.take(i, axis, mode="clip")*(1-f)+x.take(i+1, axis, mode="clip")*f


class Detector:
    def __init__(self, library, weights):
        self.apply = ctypes.CDLL(str(library.resolve())).strokes
        self.apply.argtypes = [ctypes.c_void_p]*5+[ctypes.c_int]*2
        self.apply.restype = None
        self.prior = np.zeros((H,W), "u1")
        self.hidden = None
        if weights:
            check(sha(weights) == WEIGHTS, "wrong network")
            self.network = hud.parameters(weights)
            self.hidden = np.full((H//4,W//4,4), 128, "u1")

    def predict(self, a, b, mid):
        for x in (a, b, mid):
            check(x.shape == (H,W,4) and x.dtype == np.uint8 and x.flags.c_contiguous, "bad frame")
        flags = np.zeros_like(self.prior)
        start = perf_counter()
        self.apply(a.ctypes.data, b.ctypes.data, mid.ctypes.data,
                   self.prior.ctypes.data, flags.ctypes.data, W, H)
        elapsed = (perf_counter()-start)*1e3
        blend = ((a[..., :3].astype("i2")+b[..., :3]+1)//2).astype("u1")
        masks = {"shape": flags != 0, "adjacent": (flags&4)!=0,
                 "persistent": (flags&2) != 0, "both": (flags&7)==7,
                 "four": (flags&8)!=0, "five": (flags&16)!=0,
                 "four_side": (flags&12)==12, "five_side": (flags&20)==20}
        if self.hidden is not None:
            layers, sig, tanh, lut = self.network
            logits = hud.fixed(layers, hud.features(a,b,self.hidden))
            self.hidden = tanh[logits[...,1:]]
            def lift(table):
                return expand(expand(table[logits[...,0]].astype("f"), 1), 0)
            raw = lift(sig)
            masks["network_shape"] = (raw >= 128) & masks["shape"]
            masks["network_persistent"] = (raw >= 128) & masks["persistent"]
        for name, mask in masks.items():
            idx, = np.where(mask.ravel())
            yield name, idx, blend.reshape(-1,3)[idx], elapsed
        if self.hidden is not None:
            a,b = a[...,:3].astype("f"),b[...,:3].astype("f")
            diff = np.abs(a-b).max(axis=2).astype("u1")
            for name, confidence in (("raw",raw), ("biased",lift(lut[:256]))):
                alpha = confidence*lut[256:][diff]/65025
                weight = np.where((alpha<.002)|(confidence<.5),0,alpha)[...,None]
                changed = np.rint(mid[...,:3]*(1-weight)+(a+b)*.5*weight).astype("u1")
                idx, = np.where(np.any(mid[...,:3]!=changed,axis=2).ravel())
                yield name, idx, changed.reshape(-1,3)[idx], elapsed


def region_ids(regions):
    out = {}
    for key,(box, mask) in regions.items():
        base = np.arange(H*W,dtype=np.int32).reshape(H,W)[box]
        out[key] = (base if mask is None else base[mask]).ravel()
    return out


def evaluate(mid, target, versions, regions):
    def color(x):
        return x[...,:3].reshape(-1,3)
    base, ref = color(mid), color(target).astype("i2")
    err = np.abs(base-ref)
    old = err.sum(axis=1,dtype="i2")
    bad = err.max(axis=1)>=64
    row = dict(base=int(old.sum()), pixels=len(old), severe=int(bad.sum()), variants={},
               regions={k:dict(pixels=len(i),base=int(old[i].sum()),severe=int(bad[i].sum()))
                        for k,i in regions.items()})
    for name, idx, pred, ms in versions:
        row["host_ms"] = ms
        e = np.abs(pred.astype("i2")-ref[idx])
        delta = np.zeros(H*W, "i2")
        delta[idx] = e.sum(axis=1,dtype="i2")-old[idx]
        now = e.max(axis=1)>=64
        fixed = idx[bad[idx] & ~now]
        new = idx[~bad[idx] & now]
        # Zero-fill the last partial row of patches for a fixed area denominator.
        sums = np.pad(delta,(0,8*W)).reshape(34,32,60,32).sum((1,3),dtype="i4")
        parts = {}
        # Distinguish an untouched region from offsetting improvements and losses.
        edits = {}
        changed = np.zeros(H*W, "u1")
        changed[idx] = 1
        for k,i in regions.items():
            parts[k] = int(delta[i].sum())
            edits[k] = int(changed[i].sum())
        row["variants"][name] = dict(delta=int(delta.sum()), fixed=len(fixed), new=len(new),
                changed=len(idx), worst=int(sums.max()), best=int(sums.min()), regions=parts, edits=edits)
    return row


def score(args, real, refs, groups, boxes):
    check(len(refs)==2*len(real)-1 and len(groups)==len(real)-1, "timeline")
    detector = Detector(args.library,args.weights)
    mids = interpolate(args.renderer.resolve(), "70", real)
    ids = region_ids(boxes)
    results = []
    for i,m in enumerate(mids):
        pred = detector.predict(real[i],real[i+1],m)
        results.append(evaluate(m, refs[2*i+1], pred, ids))
    return dict(input=hashlib.sha256(real).hexdigest(), mid_sha256=hashlib.sha256(mids).hexdigest(),
                truth=hashlib.sha256(b"".join(hashlib.sha256(r).digest() for r in refs[1::2])).hexdigest(),
                groups=groups, pairs=results)


def scene(args, name, targets, groups, boxes, inputs, first=0):
    out = {}
    if "native" in args.sources:
        out["native"] = score(args,np.stack(targets[::2]),targets,groups,boxes)
    for case in args.sources:
        if case=="native":
            continue
        t = Trial(args.cross if case=="cross" else args.resolve,args.vertex,args.out.parent)
        def callback(a, trace):
            expect = np.arange(len(a))>=7 if case!="spatial" else np.zeros(len(a),bool)
            check(np.array_equal(trace[:,1]==8,expect), "admission")
            return score(args,a[7:],targets,groups,boxes)
        t.run(name+"-"+case,720,"lite",inputs(case=="spatial"),
              ledger(first,len(groups)+8,"spatial" if case=="spatial" else "hybrid"), callback)
        out[case]=dict(t.results[name+"-"+case],device=t.device)
    return out


def analytic(args,d):
    name = "forward" if d==1 else "reverse"
    refs,groups = analytic_targets(d,args.glyphs)
    masks=overlays(720,args.glyphs)
    def inputs(spatial):
        data = np.empty((20,720,1280,4),"u1")
        for i,x in enumerate(positions(d)):
            data[i]=world(720,(0,0) if spatial else RGSS[i%4],x)
            paint(data[i],masks)
        return data
    return scene(args,name,refs,groups,analytic_regions(args.glyphs),inputs)


def options():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ("renderer","library","out"):
        p.add_argument(name,type=Path)
    for name in ("weights","glyphs","resolve","cross","vertex","clip","adapter"):
        p.add_argument("--"+name,type=Path)
    p.add_argument("--sources",nargs="+",choices=("native","hybrid","cross","spatial"),default=["native"])
    p.add_argument("--directions",nargs="+",type=int,choices=(1,-1),default=[1,-1])
    args=p.parse_args()
    check(not args.out.exists() and len(set(args.sources))==len(args.sources), "fresh results")
    for key in set(args.sources)-{"native"}:
        check(args.vertex and (args.cross if key=="cross" else args.resolve), "missing resolve")
    return args


def pins(args):
    return {k:sha(p) for k,p in vars(args).items() if isinstance(p,Path) and k not in ("glyphs","out","clip")}


def save(args, hashes, scenes):
    check(hashes==pins(args),"binary changed")
    with args.out.open("x",encoding="utf8") as f:
        json.dump(dict(pins=hashes,scenes=scenes),f,allow_nan=False)


if __name__=="__main__":
    args=options()
    start=pins(args)
    save(args,start,{str(d):analytic(args,d) for d in args.directions})
