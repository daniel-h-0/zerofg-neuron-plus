"""Score endpoint-only choices and separate diagnostic swaps against withheld images."""
import argparse
import ctypes as ct
import json
from pathlib import Path
import hashlib

import numpy as np

H,W = 1080,1920
NAMES = ("base","cheap","strong","border","cross","supported","clamp","visible")
FOCUS = {25:(28,3),31:(29,0),37:(28,0),33:(2,16),29:(55,14)}


def frames(file):
    return np.memmap(file,mode="r",dtype=np.uint8).reshape(-1,H,W,4)


def check(value, message):
    if not value:
        raise ValueError(message)


def rgb(a):
    return a.reshape(-1,4)[:,:3]


def compare(before, after, ref):
    check(np.array_equal(before[...,3],after[...,3]),"alpha")
    changed=np.flatnonzero(before.view("u4").ravel()!=after.view("u4").ravel())
    target=rgb(ref)[changed].astype("i2")
    a=np.abs(rgb(before)[changed]-target)
    b=np.abs(rgb(after)[changed]-target)
    old=a.max(axis=1)>=64
    new=b.max(axis=1)>=64
    delta=b.sum(axis=1)-a.sum(axis=1)
    width=before.shape[1]
    y,x=divmod(changed,width)
    patch=np.bincount((y//32)*((width+31)//32)+x//32,weights=delta)
    squared=(b-a).astype("i4")*(b+a)
    return dict(edits=len(changed),better=int((delta<0).sum()),worse=int((delta>0).sum()),
                delta=int(delta.sum()),sse=int(squared.sum()),fixed=int((old&~new).sum()),
                new=int((~old&new).sum()),worst=float(patch.max(initial=0)/3072),
                best=float(patch.min(initial=0)/3072))


def render(lib):
    dll=ct.CDLL(str(lib.resolve()))
    check(dll.weak_count()==len(NAMES),"variant count")
    entry=dll.weak_vote
    entry.argtypes=[ct.c_void_p]*4
    entry.restype=ct.c_int
    def run(a,b):
        out=np.empty((len(NAMES),H,W,4),"u1")
        trace=np.empty((34,60,3+2*len(NAMES)),"i4")
        for frame in (a,b):
            check(frame.shape==(H,W,4) and frame.flags.c_contiguous and frame.dtype==np.uint8,"input")
        local=entry(*(i.ctypes.data for i in (a,b,out,trace)))
        check(local in (0,1) and np.all(out[:,:,:,3]==255),"bad output")
        return out,trace,local
    swap=dll.swap_center
    swap.argtypes=[ct.c_void_p]*3+[ct.c_int]*4+[ct.c_void_p]
    swap.restype=ct.c_int
    def counterfactual(a,b,x,y,motion):
        out=np.empty((H,W,4),"u1")
        evidence=np.empty(7,"i4")
        check(swap(a.ctypes.data,b.ctypes.data,out.ctypes.data,x,y,*motion,evidence.ctypes.data)==1,
              "expected a single motion")
        return out,evidence.tolist()
    return run,counterfactual


def stats(result,ref,focus=None):
    out,trace,local=result
    row=dict(local=local,tested=int(np.count_nonzero(trace[...,0])),probes=int(trace[...,0].sum()))
    if focus:
        x,y=focus
        row["plan"]=trace[y,x].tolist()
    for k,name in enumerate(NAMES[1:],1):
        r=compare(out[0],out[k],ref)
        r["plans"]=int(np.any(trace[...,3:5]!=trace[...,3+2*k:5+2*k],axis=2).sum())
        if focus:
            s=np.s_[y*32:y*32+32,x*32:x*32+32]
            r["tile"]=compare(out[0][s],out[k][s],ref[s])
        row[name]=r
    return row


def digest(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f,"sha256").hexdigest()


def paired(run,paths,truth,first,swap=None,reverse=False):
    check(all((p/"after.txt").is_file() for p,_ in paths),"unfinished capture")
    streams=[[frames(p/(prefix+"-"+s+".rgba")) for s in ("real","mid")] for p,prefix in paths]
    check(all(len(x)==12 for arm in streams for x in arm),"incomplete readback")
    target=frames(truth)
    rows=[]
    for i in range(1,12):
        label=first+2*i
        a,b=(i,i-1) if reverse else (i-1,i)
        images=[run(real[a],real[b]) for real,_ in streams]
        if not reverse:
            for data,(_,mid) in zip(images,streams,strict=True):
                check(np.array_equal(data[0][0],mid[i]),"different base midpoint "+str(label))
        row=dict(label=label)
        for key,data in zip(("a","b"),images):
            row[key]=stats(data,target[label],FOCUS.get(label))
        if len(images)==2:
            if not reverse and label in (25,31,37) and swap:
                x,y=FOCUS[label]
                s=np.s_[32*y:32*y+32,32*x:32*x+32]
                for (real,_),key,other,(out,_,_) in zip(streams,"ab","ba",images,strict=True):
                    mid,facts=swap(real[i-1],real[i],x,y,row[other]["plan"][3:5])
                    check(facts[:2]==row[key]["plan"][3:5],"wrong starting plan")
                    row[key]["swap"]=dict(evidence=facts,tile=compare(out[0][s],mid[s],target[label][s]))
            def large(a,b):
                return np.abs(a[...,:3].astype("i2")-b[...,:3]).max(-1)>=64
            left,right=[result[0] for result in images]
            original=large(left[0],right[0])
            row["split"]={}
            for k,name in enumerate(NAMES):
                now=large(left[k],right[k])
                row["split"][name]=dict(count=int(now.sum()),introduced=int((now&~original).sum()),
                                        removed=int((original&~now).sum()))
                if label in FOCUS:
                    x,y=FOCUS[label]
                    row["split"][name]["tile"]=int(now[32*y:32*y+32,32*x:32*x+32].sum())
        rows.append(row)
    return rows


def native(run,src):
    n=min((len(src)-1)//2,12)
    check(n>=6,"short input")
    rows=[]
    for i in range(n):
        out=run(src[2*i],src[2*i+2])
        rows.append(stats(out,src[2*i+1]))
    return dict(pairs=rows,sha=hashlib.sha256(src[:2*n+1]).hexdigest())


def extra(run,root,video):
    import sys
    import subprocess
    sys.path.insert(0,str(root.parent/"tools/thor-npu/ideas/neural_upscale/comparison/phase"))
    from fixtures import world
    for name in "ash canal canton garden hall isle mushroom port quay ruin tower trade".split():
        yield name,native(run,frames(root/f"zerosr-resolve/mw{name}-720-0/native.rgba"))
    for speed in (.5,-.5,4.25,-4.25):
        yield f"scroll{speed}",native(run,np.stack([world(1080,(0,0),speed*i*.5) for i in range(25)]))
    for second,skip in ((165,34),(512,31)):
        command=["ffmpeg","-nostdin","-loglevel","error","-ss",str(second),"-threads","3","-i",str(video),
                 "-frames:v","25","-vf",f"trim=start_frame={skip},setpts=PTS-STARTPTS,scale=1920:1080:flags=area",
                 "-fps_mode","passthrough","-pix_fmt","rgba","-f","rawvideo","-"]
        data=subprocess.run(command,capture_output=True,check=True,timeout=90).stdout
        src=np.frombuffer(data,"u1").reshape(25,H,W,4)
        yield f"f{second}",native(run,src)
        del src,data


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("library",type=Path)
    p.add_argument("set",choices=["capture","reverse","holdout","extra"])
    p.add_argument("root",type=Path)
    p.add_argument("--video",type=Path)
    args=p.parse_args()
    run,swap=render(args.library)
    root=args.root
    if args.set=="extra":
        check(args.video and args.video.is_file(),"supply private F1 input")
        results=dict(extra(run,root,args.video))
    elif args.set in ("capture","reverse"):
        f1=root/"zero-next-layer/grid-lite/suite-bound/paired"
        paths=[(f1/"Original/run-08f74a43bce743229c9184ff69bcfb20","npu60"),
               (f1/"Bound/run-8503975f70fe4c78a648c6a5a6414a69","npu60")]
        expected=["46c20b926a580d1e3e9d7522f2a7b92043203226e52ab320c9500d2619f9446a",
                  "13f064ca1c84922d1187fb11c63447cc3bf0dc43a188d399f7134af474c4a373",
                  "2be34a74fee070ab98414b27bd367edab805f74fc393e6d1f82af29e089f6ada",
                  "cbd56249c837800af93889a56e4cadf48c7bef16f73faa86d3dca2b527ec69e6"]
        check([digest(p/(s+"-"+t+".rgba")) for p,s in paths for t in ("real","mid")]==expected,"changed F1 run")
        ref=root/"zero-next/f1x32/reference.rgba"
        check(digest(ref)=="d7bd4070c70cb8a52135f4438844da3bb6d23f8994d4a9a2603d102b279855b5","F1 truth")
        results=paired(run,paths,ref,23,swap,reverse=args.set=="reverse")
    else:
        results={}
        base=root/"zerosr-resolve"
        for n in range(12):
            results["game"+str(n)]=native(run,frames(base/f"game-720-{n}/truth.rgba"))
        for name in ("fort","market","hud","snow","ravine","shore","bridge","guild"):
            results[name]=native(run,frames(base/f"mw{name}-720-0/native.rgba"))
        z=root/"zerofg-npu-20261212/paired-phase"
        hud=z/"stroke-detail/balanced-ready/A"
        [folder]=hud.glob("run-b2c62be9*")
        check(digest(folder/"npu60-real.rgba")=="3d001674a7568d2bf42ff5058588984c4e7d12b82073e49af1ad998fe96b8ad9",
              "HUD endpoints")
        reference=z/"worker-ab/fixture/reference.rgba"
        meta=reference.with_name("manifest.json")
        check(digest(meta)=="c1d1a5e3e37c1e2bce474ae707dfcf55a177a6a7a4b8d16588e91713a1f6fa7c" and
              digest(reference)==json.loads(meta.read_text())["files"][reference.name],"HUD truth")
        results["hud_replay"]={"pairs":[r["a"] for r in paired(run,[(folder,"npu60")],
                                         reference,23)]}
    print(json.dumps(results,indent=2))


if __name__=="__main__":
    main()
