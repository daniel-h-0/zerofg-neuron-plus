"""Bounded, local-only 32-input fixture for the private Turnip and HTP/HVX probes."""
import argparse
import json
from pathlib import Path
import sys

import numpy as np

HERE=Path(__file__).resolve().parent
SUITE=HERE.parents[6]/"ideas/jitter_trial/suite"
sys.path.insert(0,str(HERE.parent))
from moving import digits
from study import RGSS, check, overlays, paint, sha, world
from fixtures import glyphs, reference
sys.path.insert(0,str(SUITE))
from fixture import write


def coordinate(t):
    return 4.25*(16-abs(16-t))


def letters(image, t, caption):
    h=image.shape[0]
    def stamp(mask,x,y):
        i,j=round(y*h/1080),round(x*h/1080)
        roi=image[i:i+mask.shape[0],j:j+mask.shape[1],:3]
        alpha=mask[...,None].astype("f")
        roi[:]=np.rint(roi*(1-alpha)+np.asarray([254,218,157])*alpha).astype("u1")
    stamp(caption,1050+6*(abs(16-t)-8),114)
    updates=sum(t>=i+(.25 if i%2 else .75) for i in range(32))
    stamp(digits(h,9983+updates),1254,492)


def run(out,root):
    out.mkdir()
    for name in ("plain","rgss"):
        (out/name).mkdir()
    fixed=overlays(720,root)
    caption={h:glyphs(root,h,"caption",11) for h in (720,1080)}
    with (out/"reference.rgba").open("xb") as f:
        for half in range(64):
            t=half*.5
            x=coordinate(t)
            ref=reference(x,root)
            letters(ref,t,caption[1080])
            f.write(ref)
            if half%2:
                continue
            i=half//2
            for name,offset in (("plain",(0,0)),("rgss",RGSS[i%4])):
                frame=world(720,offset,x)
                paint(frame,fixed)
                letters(frame,t,caption[720])
                frame.tofile(out/name/f"in_{i:02d}.rgba")
    finish(out)


def finish(out):
    write(out/"pair",out/"plain",720,0,32)
    files={}
    for folder,pattern,n,expected in (("plain","*.rgba",32,1280*720*4),
                                     ("rgss","*.rgba",32,1280*720*4),
                                     ("pair","frame*",32,1280*720+1920*1080*4)):
        items=list((out/folder).glob(pattern))
        check(len(items)==n and all(x.stat().st_size==expected for x in items),"fixture shape")
        files.update({x.relative_to(out).as_posix():sha(x) for x in sorted(items)})
    ref=out/"reference.rgba"
    check(ref.stat().st_size==64*1920*1080*4,"reference length")
    files[ref.name]=sha(ref)
    manifest=dict(files=files,source_height=720,output_height=1080,phase=RGSS,
                  pair_mid=list(range(1,16,2)),sequence_mid=list(range(23,47,2)),
                  sequence_real=list(range(24,48,2)),single_mid=29,single_real=30,
                  producer={str(p.name):sha(p) for p in (Path(__file__),SUITE/"fixture.py",HERE.parent/"moving.py")})
    with (out/"manifest.json").open("x",encoding="utf8") as f:
        json.dump(manifest,f,indent=2)
    print("Reference",files[ref.name],"manifest",sha(out/"manifest.json"))


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("output",type=Path)
    p.add_argument("glyphs",type=Path)
    args=p.parse_args()
    run(args.output,args.glyphs)
