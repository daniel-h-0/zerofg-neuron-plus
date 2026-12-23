"""Check isolated adapter bytes, resets, unjittered 720p reconstructions and negative controls."""
import ctypes as ct
from time import perf_counter

import numpy as np
from PIL import Image
from study import (Detector, H, W, Trial, check, interpolate, ledger, options,
                   pins, save, score, world)
from controls import clip


def aligned(size):
    buf=np.zeros(size+127,"u1")
    start=-buf.ctypes.data%128
    return buf[start:start+size]


def picture(src):
    out=aligned(src.size).reshape(src.shape)
    np.copyto(out,src)
    return out


class Adapter:
    def __init__(self,path):
        lib=ct.CDLL(str(path.resolve()))
        lib.state_size.restype=ct.c_size_t
        lib.begin_history.argtypes=[ct.c_void_p]
        lib.begin_history.restype=None
        self.mem=aligned(lib.state_size())
        lib.begin_history(self.mem.ctypes.data)
        self.apply=lib.midpoint
        self.apply.argtypes=[ct.c_void_p]*4+[ct.c_uint64,ct.c_int]
        self.apply.restype=ct.c_int

    def pair(self,a,b,m,first,reset=False):
        return self.apply(self.mem.ctypes.data,a.ctypes.data,b.ctypes.data,m.ctypes.data,first,reset)


def verify(args,lib,frames,refs,group):
    regions={"center":(np.s_[180:900,400:1520],None)}
    result=score(args,frames,refs,[group]*(len(frames)-1),regions)
    mid=interpolate(args.renderer.resolve(),"70",frames)
    model=Detector(args.library,None)
    impl=Adapter(lib)
    cold=Adapter(lib)
    times=[]
    a=picture(frames[0])
    for i,m in enumerate(mid):
        b=picture(frames[i+1])
        output=picture(m)
        t=perf_counter()
        check(impl.pair(a,b,output,i),"adapter failed")
        times.append((perf_counter()-t)*1e3)
        _,idx,rgb,_=next(row for row in model.predict(a,b,m) if row[0]=="five")
        expected=m.copy()
        expected.reshape(-1,4)[idx,:3]=rgb
        check(np.array_equal(expected,output),"selector or alpha mismatch")
        check(len(idx)==result["pairs"][i]["variants"]["five"]["changed"],"changed count")
        if i<3:
            check(not len(idx),"cold start")
        np.copyto(output,m)
        check(cold.pair(a,b,output,2*i) and np.array_equal(m,output),"gap failed")
        a=b
    a=picture(frames[-2])
    sample=picture(mid[-1])
    check(not impl.pair(b,a,sample,len(mid),True) and np.array_equal(sample,mid[-1]),"reset failed")
    check(impl.pair(b,a,sample,len(mid)+1) and np.array_equal(sample,mid[-1]),"post-reset failed")
    check(not impl.pair(b,a,a,len(mid)+2),"alias allowed")
    result["adapter_ms"]=times
    return result


def movie(args,lib,second,skip):
    raw,changes=clip(args.clip,second,12,skip)
    check(min(changes)>.1 and max(changes)<55,"source cadence")
    results={"native":verify(args,lib,np.ascontiguousarray(raw[::2]),raw,"motion")}
    # Use spatial reconstruction on the same times. Filtered video has no injected phase.
    down=np.stack([np.asarray(Image.fromarray(frame).resize((1280,720),Image.Resampling.BILINEAR))
                   for frame in raw[::2]])
    t=Trial(args.resolve,args.vertex,args.out.parent)
    def callback(a,trace):
        check(not np.any(trace[:,1]==8),"unexpected temporal admission")
        return verify(args,lib,a,raw,"motion")
    t.run("spatial",720,"lite",down,ledger(0,len(down),"spatial"),callback)
    results["spatial"]=dict(t.results["spatial"],device=t.device)
    return results


def scroll(args,lib,speed):
    # Entire world moves. No screen-fixed layer, masks or labels.
    refs=[world(1080,(0,0),speed*i*.5) for i in range(25)]
    return {"native":verify(args,lib,np.stack(refs[::2]),refs,"scroll")}


if __name__=="__main__":
    args=options()
    lib=args.adapter
    check(lib and not args.weights,"supply standalone adapter")
    start=pins(args)
    scenes={str(s):scroll(args,lib,s) for s in (.5,-.5,4.25,-4.25)}
    if args.clip:
        for second,skip in ((165,34),(512,31)):
            scenes[f"{second}+{skip}"]=movie(args,lib,second,skip)
    save(args,start,scenes)
