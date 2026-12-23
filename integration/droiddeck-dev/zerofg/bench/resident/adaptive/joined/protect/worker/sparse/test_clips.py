"""Score the sparse selector on fixed endpoints. It never receives labels or regions."""
import argparse
import hashlib
import json
from pathlib import Path
import sys
import numpy as np

sys.path.insert(0,str(Path(__file__).resolve().parents[2]))
from study import H, W, check, sha, interpolate, region_ids, analytic_regions
from verify import Adapter, picture
from controls import clip

def frames(path):
    return np.memmap(path,dtype="u1",mode="r").reshape(-1,H,W,4)


def measure(args,src,mid,truth,regions,full=None):
    check(len(src)==1+len(mid)==1+len(truth),"unmatched frame counts")
    sparse=Adapter(args.library)
    dense=Adapter(args.dense)
    stats=[]
    prev=np.zeros((H,W),dtype="u1")
    for i,m in enumerate(mid):
        a,b=picture(src[i]),picture(src[i+1])
        c,d=picture(m),picture(m)
        check(dense.pair(a,b,d,i),"full selector")
        count=sparse.pair(a,b,c,i)
        check(0<=count<=72,"tile budget")
        edits=np.any(m!=c,axis=-1)
        check(np.array_equal(c[edits],d[edits]),"new decision outside full variant")
        if full is not None and i>=3:
            check(np.array_equal(full[i],d),"host and device selector differ")
        check(np.array_equal(c[...,3],m[...,3]),"alpha changed")
        check(i>=3 or not edits.any(),"prior stream leak")
        target=truth[i,...,:3].astype("i2")
        errors=np.abs(m[...,:3]-target)
        before=errors.sum(axis=2,dtype="i2")
        severe=errors.max(axis=2)>=64
        # Endpoint variation is a proxy only, especially on occluding geometry.
        movement=np.abs(a[...,:3].astype("i2")-b[...,:3]).mean(axis=2)
        moving=movement.reshape(H//8,8,W//8,8).mean(axis=(1,3))>=12
        moving=moving.repeat(8,axis=0).repeat(8,axis=1)
        prev=np.where(edits,prev+1,0).astype("u1")
        row=dict(tiles=count,base=int(before.sum()),streak=int(prev.max()))
        for key,out in (("dense",d),("sparse",c)):
            mask=np.any(m!=out,axis=-1)
            now=np.abs(out[mask,:3].astype("i2")-target[mask])
            new=now.max(axis=1)>=64
            delta=np.zeros((H,W),dtype="i2")
            delta[mask]=now.sum(axis=1)-before[mask]
            patches=np.pad(delta,((0,8),(0,0))).reshape(34,32,60,32).sum(axis=(1,3))
            row[key]=dict(n=int(mask.sum()),gain=-int(delta.sum()),
                fixed=int(np.sum(severe[mask]&~new)),new=int(np.sum(~severe[mask]&new)),
                worse=int((delta>0).sum()),worst=int(patches.max()),
                moving=int((mask&moving).sum()),moving_worse=int(((delta>0)&moving).sum()),
                moving_new=int(np.sum(~severe[mask]&new&moving[mask])),
                regions={k:[len(ids),int(mask.flat[ids].sum()),int(before.flat[ids].sum()),
                            int(delta.flat[ids].sum())] for k,ids in regions.items()})
        stats.append(row)
    def total(k):
        r=[x[k] for x in stats]
        return dict(**{v:sum(x[v] for x in r) for v in ("n","gain","fixed","new","worse","moving","moving_worse","moving_new")},
                    worst=max(x["worst"] for x in r)/3072,regressed=sum(x["gain"]<0 for x in r),
                    regions={name:np.sum([x["regions"][name] for x in r],axis=0).tolist() for name in regions})
    return dict(input=hashlib.sha256(np.ascontiguousarray(src)).hexdigest(),
                midpoint=hashlib.sha256(mid).hexdigest(),pairs=len(mid),
                tiles=[x["tiles"] for x in stats],streak=max(x["streak"] for x in stats),
                base=sum(x["base"] for x in stats),rows=stats,dense=total("dense"),sparse=total("sparse"))


def replay(args):
    def run(arm,tag):
        [d]=(args.fast/arm).glob("run-"+tag+"*")
        check((d/"after.txt").is_file(),"unfinished")
        return d
    a=run("A","51d524da")
    b=run("B","17cff6b7")
    check(sha(a/"npu60-real.rgba")==sha(b/"npu60-real.rgba"),"endpoints differ")
    actual=frames(a/"npu60-real.rgba")
    baseline=frames(a/"npu60-mid.rgba")[1:]
    protected=frames(b/"npu60-mid.rgba")[1:]
    labels=frames(args.reference)[25:46:2]
    boxes=analytic_regions(args.glyphs)
    boxes.update(changing=(np.s_[486:582,1248:1476],None),caption=(np.s_[108:204,996:1836],None))
    return measure(args,actual,baseline,labels,region_ids(boxes),protected)


def game(args,path):
    if path.suffix.lower()==".rgba":
        raw=frames(path)[:25]
    else:
        second,skip=map(int,args.seek.split(","))
        raw,_=clip(path,second,12,skip)
    raw=raw[:len(raw)-(len(raw)%2==0)]
    check(13<=len(raw)<=25,"need a short high-rate clip")
    diffs=[float(np.abs(u[::4,::4,:3].astype("i2")-v[::4,::4,:3]).mean()) for u,v in zip(raw,raw[1:])]
    check(min(diffs)>.1 and max(diffs)<55,"source duplicates or discontinuity")
    real=np.ascontiguousarray(raw[::2])
    mids=interpolate(args.renderer.resolve(),"70",real)
    result=measure(args,real,mids,raw[1::2],region_ids(dict(center=(np.s_[180:900,400:1520],None))))
    return dict(result,changes=diffs)


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("library",type=Path)
    p.add_argument("dense",type=Path)
    p.add_argument("--clip",type=Path)
    p.add_argument("--seek",default="165,34")
    p.add_argument("--renderer",type=Path)
    p.add_argument("--reference",type=Path)
    p.add_argument("--glyphs",type=Path)
    p.add_argument("--fast",type=Path)
    args=p.parse_args()
    result=game(args,args.clip) if args.clip else replay(args)
    print(json.dumps(result,indent=2))
