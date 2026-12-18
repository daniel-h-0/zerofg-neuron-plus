"""Verify that the comparison used matching inputs and outputs, then report all losses."""
import argparse
import json
from pathlib import Path
from statistics import median

from report import grouped, metrics
from study import WEIGHTS, check


def read(path):
    with path.open(encoding="utf8") as f:
        return json.load(f)


def audit(joined, reference, moving, held, verify):
    pins=reference["pins"]
    check(pins["renderer"]==joined["renderer"] and pins["vertex"]==joined["vertex"] and
          pins["resolve"]==joined["resolves"]["current"] and pins["cross"]==joined["resolves"]["cross"],
          "different joined renderer")
    for data in (moving, held, verify):
        for key in ("library","renderer"):
            check(pins[key]==data["pins"][key], "candidate or renderer changed")
    for data in (moving, verify):
        check(data["pins"]["resolve"]==pins["resolve"] and data["pins"]["vertex"]==pins["vertex"],
              "different compositor")
    check(pins["cross"]==moving["pins"]["cross"],"different cross input")
    check(held["pins"]["weights"]==WEIGHTS,"missing network comparator")
    for d, scene in (("1","forward"),("-1","reverse")):
        for kind in ("native","hybrid","spatial","cross"):
            m=moving["scenes"][d][kind]
            check(len(m["pairs"])==12,"missing moving control")
            if kind=="native":
                continue
            label="hybrid" if kind=="cross" else kind
            base=joined["results"]["cross" if kind=="cross" else "current"][scene+"-"+label]
            trial=reference["scenes"][d][kind]
            check(base["input_sha256"]==trial["input_sha256"] and base["rows"]==trial["rows"] and
                  base["midpoints"]["70"]["sha256"]==trial["mid_sha256"],"baseline changed")
    for scene in ("165+34","512+31"):
        x=held["scenes"][scene]["native"]
        y=verify["scenes"][scene]["native"]
        check(len(x["pairs"])==12 and all(x[k]==y[k] for k in ("input","mid_sha256","truth")),
              "source or timing mismatch")
        for first, second in zip(x["pairs"],y["pairs"],strict=True):
            for metric in ("fixed","new","delta","changed","worst","best"):
                check(first["variants"]["five"][metric]==second["variants"]["five"][metric],
                      "different adapter replay")
    print("source group wins ties losses fixed new changed worst32")
    for data in (reference, moving, verify):
        for scene,kind,group,rows in grouped(data):
            check(rows,"excluded input")
            v=[r["variants"]["five"] for r in rows]
            wins=sum(r["delta"]<0 for r in v)
            base,trial,losses=metrics(rows,"five")
            print(scene, kind, group, wins, len(rows)-wins-losses, losses,
                  *(sum(r[k] for r in v) for k in ("fixed","new","changed")),
                  f'{max(r["worst"] for r in v)/3072:.4f}',f"{base:.6f} -> {trial:.6f}")
            if group=="change":
                print("  region edits", {k:sum(r["edits"][k] for r in v) for k in v[0]["edits"]})
    elapsed=[t for runs in verify["scenes"].values() for r in runs.values() for t in r["adapter_ms"]]
    print(len(elapsed),"standalone calls, median ms",median(elapsed))


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    for label in ("joined","reference","moving","held","verify"):
        p.add_argument(label,type=Path)
    args=p.parse_args()
    audit(*(read(path) for path in vars(args).values()))
