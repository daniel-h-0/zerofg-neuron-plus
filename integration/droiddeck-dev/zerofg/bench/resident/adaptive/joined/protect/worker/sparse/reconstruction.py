"""Spatial 720p to 1080p probes with frame generation on the host and no history leak."""
import argparse
import json
from pathlib import Path

import numpy as np
from PIL import Image
from test_clips import check, clip, interpolate, measure, analytic_regions, region_ids, sha
from study import Trial, ledger, overlays, paint


def run(args):
    binary=args.phase/"phase.exe"
    vertex=args.phase/"triangle.spv"
    check(sha(binary)=="307f189318a6d3e28f440f84ae259112f112341d9e5fce2c3b9f645ad7ce6ea9"
          and sha(vertex)=="0d5cdaee7f796b7e9cebc412d4e476dce048a8d9a41fcf534425adb224d07e5e"
          and sha(args.renderer)=="c9b6a7c111c4f308abab75465f930c866030c34d72e090bf4583e88da88c033c",
          "recheck replay versions")
    trial=Trial(binary,vertex,args.output.parent)
    for t,skip in ((165,34),(512,31)):
        raw,changes=clip(args.video,t,12,skip)
        check(min(changes)>.1 and max(changes)<55,"cadence change")
        # The clean arm scores only the original video. The other arm tests
        # the two fixed glyphs against novel backgrounds as a positive control.
        for added in (False,True):
            low=np.stack([np.asarray(Image.fromarray(frame).resize((1280,720),Image.Resampling.BILINEAR))
                          for frame in raw[::2]])
            truth=raw[1::2].copy()
            ids={}
            if added:
                for stream,h in ((low,720),(truth,1080)):
                    glyphs=overlays(h,args.glyphs)[2:]
                    for frame in stream:
                        paint(frame,glyphs)
                ids=region_ids({k:v for k,v in analytic_regions(args.glyphs).items()
                                if k in ("counter_ink","compass_ink")})
            def evaluate(src,trace):
                check(not np.any(trace[:,1]==8),"unexpected temporal admission")
                mid=interpolate(args.renderer.resolve(),"70",src)
                return dict(metrics=measure(args,src,mid,truth,ids))
            trial.run(f"{t}-"+("added" if added else "clean"),720,"lite",low,
                      ledger(0,len(low),"spatial"),evaluate)
    with args.output.open("x",encoding="utf8") as file:
        json.dump(trial.results,file,indent=2)


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    for arg in ("library","dense","renderer","phase","video","glyphs","output"):
        parser.add_argument(arg,type=Path)
    run(parser.parse_args())
