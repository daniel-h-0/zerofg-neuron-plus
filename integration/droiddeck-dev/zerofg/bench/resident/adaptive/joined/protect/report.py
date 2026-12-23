"""Print per-group paired MAE, count tails and timing without averaging different scenes."""
import argparse
import json
from pathlib import Path
from statistics import median


def grouped(data):
    for name,runs in data["scenes"].items():
        if "excluded" in runs:
            yield name,"excluded","cadence",[]
            continue
        for kind,run in runs.items():
            for group in dict.fromkeys(run["groups"]):
                yield name,kind,group,[r for r,g in zip(run["pairs"],run["groups"]) if g==group]


def metrics(rows, key, region=None):
    r=[x["variants"][key] for x in rows]
    baseline=[x["regions"][region] if region else x for x in rows]
    differences=[x["regions"][region] if region else x["delta"] for x in r]
    scale=sum(x["pixels"] for x in baseline)*3
    base=sum(x["base"] for x in baseline)/scale
    return base,base+sum(differences)/scale,sum(v>0 for v in differences)


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("file",type=Path)
    p.add_argument("--regions",nargs="+",default=[])
    p.add_argument("--variants",nargs="+")
    p.add_argument("--group")
    args=p.parse_args()
    data=json.loads(args.file.read_text(encoding="utf8"))
    for name,src,group,rows in grouped(data):
        if args.group and args.group!=group:
            continue
        if not rows:
            print(name,"excluded")
            continue
        print(name,src,group,len(rows),"pairs, host median ms",round(median(x["host_ms"] for x in rows),3))
        print("test base trial losses fixed new changed worst32",*args.regions)
        for key in args.variants or rows[0]["variants"]:
            v=[x["variants"][key] for x in rows]
            base,trial,losses=metrics(rows,key)
            print(key,f"{base:.6f}",f"{trial:.6f}",losses,
                  *(sum(x[j] for x in v) for j in ("fixed","new","changed")),
                  round(max(x["worst"] for x in v)/3072,2),
                  *(f"{a:.3f}/{b:.3f}" for a,b,_ in [metrics(rows,key,r) for r in args.regions]))
