"""Compare two selectors on translated HUD replays and exact-midpoint alias controls."""
import argparse
import json
from pathlib import Path

import numpy as np

from test_clips import Adapter, H, W, analytic_regions, check, frames, picture, region_ids, sha
from study import interpolate, world


def translated(args):
    run=args.fast/"A"/"run-51d524da14af4cb29ac53d98bb1f3f9b"
    check((run/"after.txt").is_file(),"unfinished replay")
    real,mid=(run/("npu60-"+name+".rgba") for name in ("real","mid"))
    check(sha(real)=="3d001674a7568d2bf42ff5058588984c4e7d12b82073e49af1ad998fe96b8ad9"
          and sha(mid)=="9fcf1b157d8cb3e8927e452d20b931756918f6a8aaf699fb28ee85379a0cd4f8",
          "wrong replay")
    manifest=args.fixture/"manifest.json"
    check(sha(manifest)=="c1d1a5e3e37c1e2bce474ae707dfcf55a177a6a7a4b8d16588e91713a1f6fa7c",
          "wrong fixture")
    ref=args.fixture/"reference.rgba"
    check(sha(ref)==json.loads(manifest.read_text())["files"][ref.name],"wrong reference")
    src,base,truth=frames(real),frames(mid)[1:],frames(ref)[25:46:2]
    masks=analytic_regions(args.glyphs)
    masks.update(changing=(np.s_[486:582,1248:1476],None),caption=(np.s_[108:204,996:1836],None))
    ids=region_ids({k:masks[k] for k in ("compass_ink","counter_ink","changing","caption","cable","fence")})
    # Reuse the same 16 positions as the exploratory co-occurrence test.
    # Cyclic translation is only a probe of the selector's sensitivity to alignment.
    for reverse in (False,True):
        for j in range(16):
            dx,dy=(11+37*j)%128,(5+7*j)%16
            def move(frame):
                return picture(np.roll(frame,(dy,dx),axis=(0,1)))
            models=[Adapter(lib) for lib in (args.sparse,args.detail)]
            stats=[{k:dict(edits=0,gain=0,fixed=0,new=0,worse=0) for k in ids} for _ in models]
            a=move(src[-1 if reverse else 0])
            for i in range(len(base)):
                n=len(base)-1-i if reverse else i
                b=move(src[n if reverse else n+1])
                m=move(base[n])
                for model,totals in zip(models,stats):
                    out=picture(m)
                    check(0<=model.pair(a,b,out,i)<=72,"tile bound")
                    changed=np.flatnonzero(m.view("u4").ravel()!=out.view("u4").ravel())
                    check(i>=3 or not len(changed),"cold change")
                    y,x=divmod(changed,W)
                    idx=((y-dy)%H)*W+(x-dx)%W
                    label=truth[n].reshape(-1,4)[idx,:3].astype("i2")
                    before=np.abs(base[n].reshape(-1,4)[idx,:3]-label)
                    after=np.abs(out.reshape(-1,4)[changed,:3]-label)
                    # Search the sorted original pixel IDs. Labels never enter the selector.
                    for k,points in ids.items():
                        mask=points[np.minimum(np.searchsorted(points,idx),len(points)-1)]==idx
                        old=before[mask].max(axis=1)>=64
                        new=after[mask].max(axis=1)>=64
                        gain=before[mask].sum(axis=1)-after[mask].sum(axis=1)
                        r=totals[k]
                        r["gain"]+=int(gain.sum())
                        r["edits"]+=len(gain)
                        r["fixed"]+=int((old&~new).sum())
                        r["new"]+=int((~old&new).sum())
                        r["worse"]+=int((gain<0).sum())
                a=b
            yield dict(dx=dx,dy=dy,reverse=reverse,sparse=stats[0],detail=stats[1])


def patterns(args):
    # Motion by one period hides a half-period displacement. The copy of the
    # perfect midpoint is a deliberate stress input. All edits are errors.
    extra=args.suite=="extra"
    narrow=args.suite in ("narrow","shaded","mixed","fractional")
    periods=(10,18,22,28,36) if extra else (8,12,16,24,32,40)
    if narrow:
        periods=range(10,47,4) if args.suite=="narrow" else range(12,49,4)
    if args.suite=="fractional":
        periods=range(14,51,4)
    for p in periods:
        raw=[picture(world(H,(0,0),p*i)) for i in (0,1,2,3,4,3.5)]
        for phase in range(4):
            left,top,w=(779,389,113) if extra else (640,260,88)
            if narrow:
                left,top,w=913,226,74
            height=164 if narrow else 210
            Y,X=np.mgrid[top:top+height,left:left+w]
            x,y=X+phase,Y+phase
            if narrow:
                x,y=X+3*phase,Y+5*phase
            def shapes(u):
                v=y%(19 if narrow else 24)
                if extra:
                    return dict(posts=(u<3)&(v<17),slashes=(u+y//2)%p<3,
                                rungs=(u<3)|((u<10)&(v%9<3)),
                                lattice=((u+y)%p<2)|((u-y)%p<2),
                                outlined=(u<10)&(v<14))
                common=dict(bar=(u<4)&(v<12),
                            angled=(u+y//3)%p<3,cross=(u<3)|(v<2),
                            fork=(v<11)&((u<3)|((u<9)&(v<3))),
                            arch=(v<11)&((u<3)|((u<9)&(v<3))|((u>=7)&(u<10))))
                if narrow:
                    return dict(common,diagonal=((u+y//2)%p<3)|((u-y//2)%p<2),
                                weave=(u<3)|((u<11)&(v%7<2)))
                return dict(common,dots=(u<4)&(v<4),thin=u<2)
            for shape,mask in shapes(x%p).items():
                def sample(i):
                    frame=picture(raw[i])
                    u=(x+(p//2 if i==5 else 0))%p
                    crop=frame[top:top+height,left:left+w,:3]
                    active=shapes(u)[shape] if i==5 else mask
                    crop[active]=12 if extra and phase%2 else 250
                    if narrow:
                        crop[active]=250 if phase%2 else 8
                    if args.suite=="shaded":
                        # Change the illumination by 8 codes per pair. The
                        # midpoint is halfway between the final two levels.
                        tone=(175 if phase%2 else 16)+(0,8,16,24,32,28)[i]
                        crop[active]=(tone+((u+y)%23))[active,None]
                    if args.suite=="mixed":
                        # Deliberately ambiguous. Some stripes vary in
                        # brightness while others have constant coverage.
                        base=175 if phase%2 else 16
                        ramp=(0,8,16,24,32,28)[i]*((y//4)%2)
                        crop[active]=(base+ramp+(u+y)%23)[active,None]
                    if args.suite=="fractional":
                        # Screen-space foreground moves one period plus 1/16 px
                        # per pair. Interpolate the coverage at the two taps
                        # over the current background, including the held-out time.
                        cover=shapes((u+1)%p)[shape]
                        f=(phase*3+(3.5 if i==5 else i))/16
                        weight=((1-f)*active+f*cover)[...,None]
                        bg=raw[i][top:top+height,left:left+w,:3]
                        crop[:]=np.rint((1-weight)*bg+weight*(226 if phase%2 else 26))
                    if shape=="outlined":
                        crop[(u>=2)&(u<8)&(y%24>=2)&(y%24<12)]=250 if phase%2 else 12
                    return frame
                a=sample(0)
                label=sample(5)
                models=[Adapter(lib) for lib in (args.sparse,args.detail)]
                outputs=[picture(label) for _ in models]
                for i in range(4):
                    b=sample(i+1)
                    for model,out in zip(models,outputs):
                        check(0<=model.pair(a,b,out,i)<=72,"tile bound")
                        check(i==3 or np.array_equal(out,label),"cold change")
                    a=b
                errors=[int(np.count_nonzero(out.view("u4")!=label.view("u4"))) for out in outputs]
                yield dict(period=p,phase=phase,shape=shape,sparse=errors[0],detail=errors[1])


def rendered(args):
    # Revisit the surviving mixed-lighting failure with genuine mode 70
    # midpoints. Retain the same first five endpoints as the selector probe.
    y,x=np.mgrid[226:390,913:987]
    y,x=y+5,x+3
    for speed in (44,-44,42,-42):
        def frame(t):
            f=picture(world(H,(0,0),speed*t))
            u=(x+int(speed*t))%44
            mask=((u+y//2)%44<3)|((u-y//2)%44<2)
            ramp=int(8*t)*((y//4)%2)
            f[226:390,913:987,:3][mask]=(175+ramp+(u+y)%23)[mask,None]
            return f
        src=np.stack([frame(i) for i in range(8)])
        mid=interpolate(args.renderer.resolve(),"70",src)
        models=[Adapter(lib) for lib in (args.sparse,args.detail)]
        for i,m in enumerate(mid):
            truth=frame(i+.5)
            a,b=picture(src[i]),picture(src[i+1])
            result=dict(speed=speed,pair=i)
            for name,model in zip(("sparse","detail"),models):
                out=picture(m)
                check(0<=model.pair(a,b,out,i)<=72,"tile bound")
                idx=out.view("u4")[...,0]!=m.view("u4")[...,0]
                before=np.abs(m[idx,:3].astype("i2")-truth[idx,:3])
                after=np.abs(out[idx,:3].astype("i2")-truth[idx,:3])
                new=(before.max(axis=1)<64)&(after.max(axis=1)>=64)
                result[name]=dict(n=int(idx.sum()),new=int(new.sum()),
                                  gain=int(before.sum()-after.sum()))
            yield result


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("suite",choices=("alignment","development","extra","narrow","shaded","mixed","fractional","rendered"))
    parser.add_argument("--renderer",type=Path)
    for arg in ("sparse","detail","fast","fixture","glyphs"):
        parser.add_argument(arg,type=Path)
    args=parser.parse_args()
    if args.suite=="rendered" and not args.renderer:
        parser.error("rendered needs --renderer")
    it={"alignment":translated,"rendered":rendered}.get(args.suite,patterns)(args)
    print(json.dumps(list(it),indent=2))
