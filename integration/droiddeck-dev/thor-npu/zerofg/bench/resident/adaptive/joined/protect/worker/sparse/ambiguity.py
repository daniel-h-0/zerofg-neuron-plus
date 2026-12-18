"""False-lock controls. Can a moving repeated pattern pass for a fixed HUD?"""
import argparse
import json
from pathlib import Path
import numpy as np
from test_clips import H, W, Adapter, check, interpolate, measure, picture, region_ids
from study import world


def scene(position,period,offset=0,transpose=False,extent=None):
    a=world(1080,(0,0),position)
    x,y=np.arange(W)[None,:]+offset,np.arange(H)[:,None]+offset
    # The dots move an integral number of periods per pair, over a moving
    # background. At the hidden midpoint they are genuinely offset.
    u,v=(y,x) if transpose else (x,y)
    dots=((u+position)%period<4)&(v%24<4)
    if extent:
        dots&=(u>=640)&(u<640+extent)
    a[260:470,:,:3][dots[260:470]]=250
    return picture(a)


def probe(lib,period,offset,transpose,extent):
    model=Adapter(lib)
    a=scene(0,period,offset,transpose,extent)
    truth=scene(period*3.5,period,offset,transpose,extent)
    m=picture(truth)
    for i in range(4):
        b=scene(period*(i+1),period,offset,transpose,extent)
        check(0<=model.pair(a,b,m,i)<=72,"tile bound")
        if i<3:
            check(np.array_equal(m,truth),"premature edit")
        a=b
    # Directly feed an exact midpoint for this attack on the selector only.
    # Any edit is necessarily wrong. No labels enter the rendered tests.
    return int(np.any(m!=truth,axis=2).sum())


def main(args):
    results={}
    for velocity in (8,7,6,-8):
        raw=np.stack([scene(t*.5*velocity,8) for t in range(15)])
        src=np.ascontiguousarray(raw[::2])
        mid=interpolate(args.renderer.resolve(),"70",src)
        results[str(velocity)]=measure(args,src,mid,raw[1::2],region_ids({"dots":(np.s_[260:470,:],None)}))
        check(not results[str(velocity)]["sparse"]["n"],"false lock on wide dot rows")
    for name,transpose,extent in (("wide",False,None),("short",False,88),("vertical",True,None)):
        periods=(8,12,16,20,24,32) if name=="wide" else (8,16,32)
        tests={f"{p}/{phase}":probe(args.library,p,phase,transpose,extent)
               for p in periods for phase in range(4)}
        results[name]=tests
        if name=="wide":
            check(not sum(tests.values()),"wide repeating pattern changed")
    return results


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    for name in ("library","dense","renderer"):
        p.add_argument(name,type=Path)
    print(json.dumps(main(p.parse_args()),indent=2))
