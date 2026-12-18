"""Regression gate for the offline --detail packet. No video or runtime required."""
import argparse
import hashlib
import json
from pathlib import Path
from statistics import mean
from summary import GROUPS


def require(condition, why):
    if not condition:
        raise ValueError(why)


def report(root):
    def read(name):
        return json.loads((root/(name+".json")).read_text())

    local=read("local")
    score=local["sparse"]
    require(local["pairs"]==11 and score["fixed"]>500 and not score["new"],"local replay")
    # Compare error reduction with the full selector. An edit count alone
    # rewards a less selective implementation, even if the extra edits hurt.
    for name,percent in (("counter_ink",90),("compass_ink",60)):
        n,edits,before,change=score["regions"][name]
        full=local["dense"]["regions"][name][3]
        require(full<0 and -100*change>=-percent*full,name)
        print(name,edits,"edits",before/(3*n),(before+change)/(3*n))
    exclude=("changing","caption","cable","fence")
    require(not any(score["regions"][k][1] for k in exclude),"local control changed")
    shifts=read("alignment")
    expected={((11+37*j)%128,(5+7*j)%16,r) for r in (False,True) for j in range(16)}
    require(len(shifts)==32 and {(x["dx"],x["dy"],x["reverse"]) for x in shifts}==expected,
            "missing translation")
    for k in ("counter_ink","compass_ink"):
        gain=[r["detail"][k]["gain"]-r["sparse"][k]["gain"] for r in shifts]
        require(all(not r["detail"][k]["new"] for r in shifts),"new severe "+k)
        print(k,"improved/tied/worse",sum(x>0 for x in gain),gain.count(0),sum(x<0 for x in gain))
        if k=="counter_ink":
            require(min(gain)>0,"lost counter gain")
    require(not any(r["detail"][k]["edits"] for r in shifts for k in exclude),"translated control")
    dots=read("ambiguity")
    for group,n in (("short",12),("wide",24),("vertical",12)):
        require(len(dots[group])==n and not any(dots[group].values()),group)
    for speed in ("-8","6","7","8"):
        require(dots[speed]["pairs"]==7 and not dots[speed]["sparse"]["n"],speed)
    for suite,n in (("development",168),("extra",100),("narrow",280),("shaded",280),
                    ("mixed",280),("fractional",280)):
        tests=read(suite)
        require(len(tests)==n and len({(t["period"],t["shape"],t["phase"]) for t in tests})==n,suite)
        for arm in ("sparse","detail"):
            errors=[t[arm] for t in tests]
            print(suite,arm,sum(e>0 for e in errors),"failures",sum(errors),"edits")
        require(sum(t["detail"] for t in tests)<sum(t["sparse"] for t in tests),suite)
    rendered=read("rendered")
    require(len(rendered)==28 and {(r["speed"],r["pair"]) for r in rendered}==
            {(s,i) for s in (44,-44,42,-42) for i in range(7)},"rendered")
    for arm in ("sparse","detail"):
        print("rendered",arm,{k:sum(r[arm][k] for r in rendered) for k in ("n","new","gain")})
    require(not any(r["detail"]["new"] for r in rendered),"rendered false lock")
    extra=["mw"+name for name in "ash canal canton garden hall isle mushroom port quay ruin tower trade".split()]
    all_inputs=[]
    for group,names in dict(GROUPS,other=extra).items():
        records=[read(k) for k in names]
        all_inputs.extend(r["input"] for r in records)
        counts=[c for r in records for c in r["tiles"]]
        require(all(len(r["tiles"])==len(r["rows"])==r["pairs"] for r in records),group)
        require(max(counts)<=72 and not any(r["sparse"]["new"] for r in records),group)
        print(group,len(counts),"pairs",mean(counts),"mean tiles",max(counts),"peak",
              sum(r["sparse"]["n"] for r in records),"edits")
    require(len(set(all_inputs))==34,"duplicate game clip")
    print("34-stream input digest",hashlib.sha256(bytes.fromhex("".join(all_inputs))).hexdigest())
    spatial=read("resolve")
    require(set(spatial)=={str(t)+"-"+arm for t in (165,512) for arm in ("clean","added")},"spatial")
    for item,row in spatial.items():
        r=row["metrics"]
        require(r["pairs"]==12 and not r["sparse"]["new"],item)
        print(item,r["sparse"]["n"],"edits")
    host=read("worker")
    require(host["regions"]["counter_ink"]["edits"]>0 and host["new"]<=1,"host replay")
    print("host fixed/new",host["fixed"],host["new"])


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reports",type=Path)
    report(parser.parse_args().reports)
