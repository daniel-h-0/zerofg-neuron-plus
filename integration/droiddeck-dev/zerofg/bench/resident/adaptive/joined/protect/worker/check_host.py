"""Cross-check scalar worker readbacks against the independent single-band adapter."""
import argparse
import json
from pathlib import Path
import sys
import numpy as np

sys.path.insert(0,str(Path(__file__).resolve().parent.parent))
from verify import Adapter, picture
from study import check, sha
from score import SHAPE, read


def validate(root,library,fixture=None,sparse=False):
    fixture=fixture or root/"fixture"
    manifest=json.loads((fixture/"manifest.json").read_text())
    for name,digest in manifest["files"].items():
        check(sha(fixture/name)==digest,"fixture changed "+name)

    def real(i):
        path=fixture/f"pair/frame{i}"
        return picture(np.memmap(path,dtype="u1",mode="r",shape=SHAPE,offset=1280*720))

    a,b=(read(root/f"{arm}.rgba",8) for arm in "AB")
    adapter=Adapter(library)
    prev=real(0)
    edits=[]
    for i,m in enumerate(a):
        curr=real(i+1)
        expected=picture(m)
        rc=adapter.pair(prev,curr,expected,i)
        check((0<=rc<=72) if sparse else rc==1,"adapter rejected real pair")
        check(np.array_equal(expected,b[i]),"different output or alpha at "+str(i))
        edits.append(int(np.any(m!=b[i],axis=2).sum()))
        prev=curr
    check(not any(edits[:3]) and any(edits[3:]),"warmup or inactive selector")
    if not sparse:
        check(all(edits[3:]),"missing full-pass edits")
    print("Independent adapter matched all midpoints, changed pixels",edits)


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("root",type=Path)
    p.add_argument("adapter",type=Path)
    p.add_argument("--fixture",type=Path)
    p.add_argument("--sparse",action="store_true")
    args=p.parse_args()
    validate(args.root,args.adapter,args.fixture,args.sparse)
