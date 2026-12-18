"""Reduce only completed 25dd9dd8 runs. Keep raw logs and frames private."""
import argparse
from pathlib import Path
from types import SimpleNamespace
import json
import re
import numpy as np
from score import WORKER, check, sha, summarize, score

TRIALS={
    "pair":("5b21cc00 c63a61e4 e1f18f24 878adeb0",("3-2-70","1-0-70")),
    "sequence":("1f92a3bc d9b2db21 48dc86c3 97f54281",("npu60","npu60m69")),
    "single":("b6272e1c 41bfe156",("npu60j",))}
PINS={"A":"a503f49b2ad09a001bd738f4b853892fd859e644c383a2fd9dfa57cd9221653c",
      "B":"5f761eb18ecab6d2040092a590bb1370156ea5cf793973753138f87471c2055a"}
FAST={"sequence":("51d524da 17cff6b7 e7eea128 e5e1d25a",("npu60","npu60m69")),
      "single":("6714cb3c 27f726ed",("npu60j",))}


def dist(x):
    return [float(np.median(x)),float(np.quantile(x,.95,method="inverted_cdf"))]


def analyze(z,glyphs,fast=None):
    kit=fast or z/"ready"
    graph=("e909c55fb9b052534a24f79c02c9d5b7f7386fc5eb717f0cdaf9eb00d5f5493f" if fast else
           "a4b78992f0be3a9b7722312fbbb587e709c117c0d836e8800f5a161b0505f546")
    fixture=z/"fixture"
    check(sha(fixture/"manifest.json")=="c1d1a5e3e37c1e2bce474ae707dfcf55a177a6a7a4b8d16588e91713a1f6fa7c","fixture")
    inputs=json.loads((fixture/"manifest.json").read_text())["files"]
    results={}
    for layout,(ids,cases) in (FAST if fast else TRIALS).items():
        pair=layout=="pair"
        runs=[]
        common=None
        for arm,tag in zip("ABBA"[:len(ids.split())],ids.split(),strict=True):
            [d]=(kit/arm).glob("run-"+tag+"*")
            check((d/"after.txt").is_file(),"incomplete "+tag)
            def ready(when):
                lines=(d/(when+".txt")).read_text().splitlines()
                [status]=[line for line in lines if line.startswith("ready boot=")]
                check(status.endswith("delay=0") and any("beat " in line for line in lines),"postflight")
                return status
            check(ready("before")==ready("after"),"state change")
            raw=(d/"payload/sums").read_text().splitlines()
            files={p:h for h,p in (s.split("  ",1) for s in raw)}
            check(len(files)==len(raw) and files.pop(WORKER)==PINS[arm],"worker or duplicate path")
            check(files["npu_sr/ctx/zerosr15_opt3.ctx"]==graph,"context")
            check(common is None or files==common,"common payload")
            common=files
            for f in ("neuron_fg/owner1080","npu_sr/zsr_npud","pair_probe" if pair else "turnip_replay"):
                check(files[f]==sha(kit/arm/f),"mismatched "+f)
            for i in range(32):
                name=f"frame{i}" if pair else f"in_{i:02d}.rgba"
                family={"pair":"pair","sequence":"plain","single":"rgss"}[layout]
                check(files[name]==inputs[family+"/"+name],"wrong input")
            runs.append(d)
        for case in cases:
            rows=[]
            for d in runs:
                log=d/(case+".log")
                lines=log.read_text(encoding="utf8").splitlines()
                check(lines.count("PASS pairs=96")==1 and not any("FAIL" in s for s in lines),"completion")
                values=np.array([[float(v) for v in s.split(",")] for s in lines if re.match(r"^\d+,",s)])
                check(values.shape==(96,7 if pair else 13) and np.isfinite(values).all() and
                      np.array_equal(values[:,0],np.arange(96)) and values.min()>=0,"time series")
                r=dict(arm=d.parent.name,run=d.name[4:12],log=sha(log))
                if pair:
                    check("residual_layout_verified=2073600" in lines and
                          any(re.match(r"^residual_non_neutral=[1-9]",s) for s in lines),"residual")
                    r.update(fg=dist(values[:,3]),service=dist(values[:,4]),loop=dist(values[:,6]),
                             over=int(np.sum(values[:,6]>50/3)),mid=sha(d/(case+".rgba")))
                else:
                    t=summarize(log)
                    check(t["profile"]==case and t["inputs"]==32 and t["input_size"]=="1280x720","profile")
                    check((d/"driver.txt").read_text().split()[-1]=="ae808df4c4377d61087b12523500593a57af52c82f42373d610371fa0d15c4c8","Turnip")
                    r.update(worker=dist(values[:,2]),interval=dist(values[:,10]),due=dist(values[:,11]),
                             over=t["over_two_periods"],used=t["used"],skips=t["skips_with_warmup"],
                             mask=t.get("grid_bits",t["sample_grid"]),real=sha(d/(case+"-real.rgba")),
                             mid=sha(d/(case+"-mid.rgba")))
                rows.append(r)
            contrasts=[]
            for i,j in ([(0,1)] if len(rows)==2 else [(0,1),(3,2)]):
                mid=case+(".rgba" if pair else "-mid.rgba")
                if not pair and (rows[i]["mask"]!=rows[j]["mask"] or rows[i]["real"]!=rows[j]["real"]):
                    contrasts.append("different SR coverage or endpoints")
                elif rows[i]["mid"]==rows[j]["mid"]:
                    contrasts.append("identical")
                else:
                    report=score(SimpleNamespace(a=runs[i]/mid,b=runs[j]/mid,layout=layout,
                                                  kit=kit,fixture=fixture,glyphs=glyphs))
                    contrasts.append({key:report[key] for key in ("frame","regions","fixed","new","worst_patch_delta")})
            results[case]=dict(rows=rows,contrasts=contrasts)
    return results


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("z",type=Path)
    p.add_argument("glyphs",type=Path)
    p.add_argument("--fast",type=Path)
    args=p.parse_args()
    print(json.dumps(analyze(args.z,args.glyphs,args.fast),indent=2))
