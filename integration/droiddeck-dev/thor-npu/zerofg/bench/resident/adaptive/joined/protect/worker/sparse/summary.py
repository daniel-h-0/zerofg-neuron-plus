"""Verify the reported cohorts and reduce the host trials without any source footage."""
import argparse
import hashlib
import json
from pathlib import Path

GROUPS={
    "OpenMW":"mwfort mwmarket mwhud mwsnow mwravine mwshore mwbridge mwguild".split(),
    "Filtered":["game-"+str(i) for i in range(12)],
    "F1":["f165","f512"]}


def summarize(path):
    inputs=[]
    for group,names in GROUPS.items():
        cases=[]
        for name in names:
            row=json.loads((path/(name+".json")).read_text())
            if len(row["rows"])!=row["pairs"] or len(row["changes"])!=2*row["pairs"]:
                raise ValueError("incomplete "+name)
            inputs.append(row["input"])
            cases.append(row)
        print(group,sum(c["pairs"] for c in cases),"pairs",
              max(max(c["tiles"]) for c in cases),"peak tiles",
              max(c["streak"] for c in cases),"longest sparse streak")
        for method in ("dense","sparse"):
            stats=[c[method] for c in cases]
            print(method,{k:sum(x[k] for x in stats) for k in
                          ("n","fixed","new","worse","moving","moving_worse","moving_new","gain","regressed")},
                  "worst",max(x["worst"] for x in stats))
    if len(set(inputs))!=len(inputs):
        raise ValueError("duplicate real stream")
    print("input digest",hashlib.sha256(bytes.fromhex("".join(inputs))).hexdigest())
    stress=json.loads((path/"ambiguity.json").read_text())
    for direction in ("wide","vertical","short"):
        counts=list(stress[direction].values())
        print(direction,len(counts),"probes",sum(n>0 for n in counts),"failures",sum(counts),"edits")
    local=json.loads((path/"local.json").read_text())
    for name in ("dense","sparse"):
        for key in ("compass_ink","counter_ink"):
            pixels,edits,total,delta=local[name]["regions"][key]
            print(name,key,edits,"edits",total/(3*pixels),(total+delta)/(3*pixels))


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("root",type=Path)
    summarize(p.parse_args().root)
