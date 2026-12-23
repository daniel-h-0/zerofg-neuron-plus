"""Score the matched 32-source stroke fixture. Labels are never sent to the worker."""
import argparse
import json
from pathlib import Path
import re
import sys
import numpy as np

HERE=Path(__file__).resolve().parent
sys.path.insert(0,str(HERE.parent))
from study import H, W, analytic_regions, check, evaluate, region_ids, sha
sys.path.insert(0,str(HERE.parents[6]/"ideas/jitter_trial/suite"))
from turnip_metrics import summarize

SHAPE=(H,W,4)
WORKER="neuron_fg/1080/libresident_skel.so"


def read(path,count):
    check(path.stat().st_size==count*H*W*4,"wrong length "+str(path))
    return np.memmap(path,mode="r",dtype=np.uint8,shape=(count,*SHAPE))


def verify_runs(args,manifest):
    pair=args.layout=="pair"
    check(args.a.name==args.b.name,"different cases")
    case=args.a.stem if pair else args.a.stem.removesuffix("-mid")
    check(pair or args.a.name==case+"-mid.rgba","need a midpoint readback")
    family="pair" if pair else ("rgss" if "60j" in case else "plain")
    runs=[]
    for arm,path in zip("AB",(args.a,args.b)):
        root=path.parent
        checks=(root/"payload/sums").read_text().splitlines()
        files={k:v for v,k in (s.split("  ",1) for s in checks)}
        check(len(files)==len(checks),"duplicate payload entries")
        for i in range(32):
            name=f"frame{i}" if pair else f"in_{i:02d}.rgba"
            check(files[name]==manifest["files"][family+"/"+name],"input mismatch "+name)
        check(files.pop(WORKER)==sha(args.kit/arm/WORKER),"wrong worker in "+arm)
        receipt=root/(case+".log")
        log=receipt.read_text(encoding="utf8")
        passed=re.findall(r"^PASS pairs=(\d+)$",log,re.M)
        check(len(passed)==1 and "FAIL" not in log,"failed or missing pair completion")
        if pair:
            header=re.findall(r"^both open height=720 mode=(\d+) cache=(\d+) pipeline=(\d+) frames=32$",log,re.M)
            check(len(header)==1 and "-".join(header[0][1:]+header[0][:1])==case,"wrong pair probe")
            driver=None
        else:
            receipt_info=summarize(receipt)
            check(receipt_info["inputs"]==32 and receipt_info["input_size"]=="1280x720" and
                  receipt_info["profile"]==case,"wrong Turnip probe")
            driver=(receipt_info["driver"],(root/"driver.txt").read_text(),
                    receipt_info["sample_grid"],receipt_info["temporal_detail"])
        seq=re.findall(r"^sequence=(\d+) first=(\d+) grid_bits=(\d+)$",log,re.M)
        if args.layout=="sequence":
            check(len(seq)==1 and seq[0][:2]==("12","12"),"incorrect capture range")
        else:
            check(not seq,"unexpected sequence")
        runs.append((files,passed,seq,driver))
    check(runs[0]==runs[1],"mismatched payload, run length or correction mask")
    if pair:
        return None
    files=[path.with_name(case+"-real.rgba") for path in (args.a,args.b)]
    n=12 if args.layout=="sequence" else 1
    real=[read(p,n) for p in files]
    diffs=[]
    for a,b in zip(*real):
        diff=np.abs(a.astype("i2")-b)
        diffs.append([float(diff[...,:3].mean()),int(diff.max())])
    return dict(sha256=[sha(p) for p in files],rgb_mae_and_peak=diffs,
                matched=not any(peak for _,peak in diffs))


def score(args):
    meta=args.fixture/"manifest.json"
    manifest=json.loads(meta.read_text())
    ref=args.fixture/"reference.rgba"
    check(sha(ref)==manifest["files"][ref.name],"changed reference")
    real=None if args.layout.startswith("host") else verify_runs(args,manifest)
    labels={"pair":list(range(1,16,2)),"sequence":list(range(23,47,2)),"single":[29]}
    layout={"host":"pair","host-sequence":"sequence"}.get(args.layout,args.layout)
    ids=labels[layout]
    declared=manifest[layout+"_mid"]
    check((declared if isinstance(declared,list) else [declared])==ids,"label mapping")
    a,b=(read(path,len(ids)) for path in (args.a,args.b))
    truth=read(ref,64)
    boxes=analytic_regions(args.glyphs)
    boxes.update(moving_caption=(np.s_[108:204,996:1836],None),
                 changing=(np.s_[486:582,1248:1476],None))
    regions=region_ids(boxes)
    rows=[]
    for i,index in enumerate(ids):
        check(np.array_equal(a[i,...,3],b[i,...,3]),"alpha changed")
        idx=np.flatnonzero(np.any(a[i]!=b[i],axis=2))
        edits=b[i].reshape(-1,4)[idx,:3]
        row=evaluate(a[i],truth[index],[("B",idx,edits,0)],regions)
        del row["host_ms"]
        rows.append(dict(row,label=index))
    def stats(key=None):
        base=edits=delta=pixels=0
        for row in rows:
            sample=row["regions"][key] if key else row
            change=row["variants"]["B"]
            base+=sample["base"]
            pixels+=sample["pixels"]
            edits+=change["edits"][key] if key else change["changed"]
            delta+=change["regions"][key] if key else change["delta"]
        return dict(a=base/(3*pixels),b=(base+delta)/(3*pixels),edits=edits)
    changes=[r["variants"]["B"] for r in rows]
    return dict(layout=args.layout,manifest=sha(meta),a=sha(args.a),b=sha(args.b),real=real,
                frame=stats(),regions={k:stats(k) for k in regions},rows=rows,
                fixed=sum(x["fixed"] for x in changes),new=sum(x["new"] for x in changes),
                worst_patch_delta=max(x["worst"] for x in changes)/3072)


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("layout",choices=("host","host-sequence","pair","single","sequence"))
    for field in ("fixture","glyphs","a","b"):
        p.add_argument(field,type=Path)
    p.add_argument("--kit",type=Path,help="parent of the A and B OutputRoots")
    args=p.parse_args()
    if not args.layout.startswith("host") and not args.kit:
        p.error("--kit required for device readbacks")
    print(json.dumps(score(args),indent=2))
