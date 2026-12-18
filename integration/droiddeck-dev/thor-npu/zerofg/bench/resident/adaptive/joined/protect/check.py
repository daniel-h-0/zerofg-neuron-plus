"""Fast offline invariants for the five-real-frame experiment."""
import argparse
from pathlib import Path

import numpy as np
from study import H, W, Detector, check, evaluate
from verify import Adapter, picture


def test_adapter(library, executable):
    # Both contrast polarities, row and column witnesses, one edge that
    # touches the vector boundary. The flat field must stay unchanged.
    a=picture(np.full((H,W,4),120,"u1"))
    a[...,3]=255
    m=picture(a)
    a[50:150,127:130,:3]=241
    a[400:402,600:700,:3]=28
    a[300:302,:4,:3]=230
    b=picture(a)
    b[50:150,127:130,:3]=234
    b[400:402,600:700,:3]=31
    oracle=Detector(library,None)
    impl=Adapter(executable)
    for pair in range(6):
        x,y=(a,b) if pair%2==0 else (b,a)
        out=picture(m)
        _,idx,color,_=next(t for t in oracle.predict(x,y,m) if t[0]=="five")
        check(impl.pair(x,y,out,pair),"invalid result")
        expected=m.copy()
        expected.reshape(-1,4)[idx,:3]=color
        check(np.array_equal(out,expected),"diagnostic and adapter disagree")
        if pair<3:
            check(not len(idx),"early protection")
        else:
            check(len(idx)==500 and out[70,128,1]==238 and out[400,650,1]==30,
                  "missing, extra, or misrounded strokes")
    # Gap invalidates the eligibility of the next three pairs.
    for i in range(8,12):
        out=picture(m)
        check(impl.pair(a,b,out,i),"gap rejected a valid new pair")
        check(np.array_equal(out,m)==(i<11),"history leaked across gap")
    check(not impl.pair(a,b,m,12,True),"cut admitted")
    out=picture(m)
    check(impl.pair(a,b,out,13) and np.array_equal(out,m),"history leaked across cut")
    check(not impl.pair(a,b,a,14),"in-place overwrite allowed")
    # A change in red alone vetoes a stable green stroke.
    b[50:150,127:130,0]=170
    for i in range(4):
        out=picture(m)
        check(impl.pair(a,b,out,20+i),"failed channel case")
    check(out[70,128,1]==120 and out[400,650,1]==30,"RGB threshold")


def test_metric():
    m=np.zeros((H,W,4),"u1")
    m[...,3]=255
    target=m.copy()
    target[0,0,:3]=64
    idx=np.array([0,W*H-1])
    result=evaluate(m,target,[("trial",idx,np.full((2,3),64,"u1"),0.)],
                    {"first":np.array([0])})["variants"]["trial"]
    check(result["delta"]==0 and result["fixed"]==result["new"]==1,"severity or cancellation")
    check(result["edits"]["first"]==1 and result["regions"]["first"]==-192,"region count")
    check(result["worst"]==192 and result["best"]==-192,"partial last row")


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("library",type=Path)
    p.add_argument("adapter",type=Path)
    args=p.parse_args()
    test_adapter(args.library,args.adapter)
    test_metric()
    print("Stroke history, cuts, gaps, borders, polarity, alpha, channel veto and metrics passed.")
