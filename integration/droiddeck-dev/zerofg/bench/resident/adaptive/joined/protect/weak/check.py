"""Check and summarize the pinned offline consensus experiment."""
import argparse
import hashlib
import json
from pathlib import Path

from measure import check, NAMES


def metrics(rows, name):
    variants=[r[name] for r in rows]
    values=[sum(r[k] for r in variants) for k in ("plans","edits","delta","sse","fixed","new")]
    return (*values,max(r["worst"] for r in variants))


def validate(rows):
    for row in rows:
        for name in NAMES[1:]:
            m=row[name]
            check(0<=m["plans"]<=row["tested"]<=row["probes"],"proposal count")
            check(m["fixed"]+m["new"]<=m["edits"] and m["better"]+m["worse"]<=m["edits"],"pixel count")
            check(not m["edits"] or (row["local"] and m["plans"]),"edit without plan")
        for k,p in (("strong","cheap"),("border","strong"),("cross","strong"),
                    ("supported","border"),("supported","cross"),("clamp","supported"),("visible","clamp")):
            check(row[k]["plans"]<=row[p]["plans"],"non-nested plan count")


def pairs(path,reverse):
    rows=json.loads(path.read_text())
    check([r["label"] for r in rows]==list(range(25,46,2)),"F1 labels")
    a,b=([r[k] for r in rows] for k in "ab")
    validate(a+b)
    for name in NAMES:
        diff=[sum(r["split"][name][k] for r in rows) for k in ("count","removed","introduced")]
        for r in rows:
            v=r["split"][name]
            check(v["count"]==r["split"]["base"]["count"]-v["removed"]+v["introduced"],"mask accounting")
        if name=="base":
            if not reverse:
                check(diff==[4029,0,0],"reference split")
            print(name,diff)
        else:
            print(name,diff,metrics(a,name),metrics(b,name))
    expected=(6456,1,0) if reverse else (3787,245,3)
    actual=tuple(sum(r["split"]["visible"][k] for r in rows) for k in ("count","removed","introduced"))
    check(actual==expected,"visible split")
    if reverse:
        check(metrics(a,"visible")[4:6]==(332,0) and metrics(b,"visible")[4:6]==(331,0),
              "reversed visible coverage")
    else:
        for row in rows:
            if row["label"] in (25,31,37):
                for arm in "ab":
                    swapped=row[arm]["swap"]
                    tile=swapped["tile"]
                    print(row["label"],arm,swapped["evidence"],tile["sse"],tile["fixed"],tile["new"])
                    check(tile["worst"]==max(0,tile["delta"])/3072,"single-tile denominator")
                    before,after=swapped["evidence"][2:4]
                    agrees=(after-before)*tile["sse"]
                    check(agrees>0 if row["label"]==31 else agrees<0,"center swap conclusion")
        check(rows[3]["split"]["base"]["tile"]==304 and rows[3]["split"]["visible"]["tile"]==59,
              "tile 29,0")
        check(metrics(a,"visible")[4:6]==(274,0) and metrics(b,"visible")[4:6]==(537,0),
              "F1 visible coverage")


def controls(first,second):
    hold=json.loads(first.read_text())
    extra=json.loads(second.read_text())
    check(len(hold)==21 and len(extra)==18 and hold.keys().isdisjoint(extra),"suite sizes")
    inputs=hashlib.sha256()
    all_rows=[]
    for key,scene in sorted({**hold,**extra}.items()):
        rows=scene["pairs"]
        if key!="hud_replay":
            inputs.update(key.encode()+b"\0"+bytes.fromhex(scene["sha"]))
        if key.startswith("scroll") or key=="hud_replay":
            check(not any(r["visible"]["edits"] for r in rows),"scroll or HUD regression")
        all_rows+=rows
    check(inputs.hexdigest()=="56dd9fbb76d7bac99e92f2a14fe7b7f4fdf943b2ecbdc4efba2d4dfbeeb19430","controls changed")
    check(len(all_rows)==399 and sum(r["local"] for r in all_rows)==165,"control count")
    validate(all_rows)
    print("Control plans, changed pixels, change in absolute and squared errors, fixed, new, worst patch")
    for name in NAMES[1:]:
        print(name,metrics(all_rows,name))
    check(metrics(all_rows,"visible")[:6]==(3,2223,-152,-5560,0,0),"visible controls")


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    for name in ("capture","reverse","holdout","extra"):
        p.add_argument(name,type=Path)
    args=p.parse_args()
    pairs(args.capture,False)
    pairs(args.reverse,True)
    controls(args.holdout,args.extra)
