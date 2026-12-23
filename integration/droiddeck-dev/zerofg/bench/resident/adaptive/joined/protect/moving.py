"""Held-out animated lettering, changing counter, fixed text and moving world."""
import numpy as np

from study import RGSS, options, pins, save, scene, world
from fixtures import glyphs


def digits(h, value):
    # Each digit chooses a subset of seven rectangular strokes.
    palette=(0x3f,0x06,0x5b,0x4f,0x66,0x6d,0x7d,0x07,0x7f,0x6f)
    y,x=np.ogrid[:h*84//1080,:h*216//1080]
    x=(x+.5)*1080/h
    y=(y+.5)*1080/h
    code=np.asarray([palette[int(c)] for c in f"{value%10000:04d}"])[(x//54).astype(int)]
    x=x%54
    near=lambda v: np.abs(v)<2.4
    row=(x>=9)&(x<45)
    top=(y>=9)&(y<42)
    low=(y>=42)&(y<75)
    seven=(row&near(y-9),top&near(x-45),low&near(x-45),row&near(y-75),
           low&near(x-9),top&near(x-9),row&near(y-42))
    return np.logical_or.reduce([mask&((code&(1<<i))!=0) for i,mask in enumerate(seven)])


def animated(args,d):
    stamps={}
    for h in (720,1080):
        stamps[h]=[glyphs(args.glyphs,h,label,11) for label in ("caption","small","dark")]

    def draw(t,h,truth=False,spatial=False):
        # Distinct pan speed and phase start from development. Changes of displayed
        # number happen alternately before and after a midpoint.
        camera=d*(t-7)*3.5
        offset=(0,0) if truth or spatial else RGSS[(int(t)+2)%4]
        frame=world(2160 if truth else h,offset,camera)
        if truth:
            frame=((frame.reshape(1080,2,1920,2,4).sum((1,3),dtype="u2")+2)//4).astype("u1")

        def stamp(mask,x,y,rgb,alpha):
            i,j=round(y*h/1080),round(x*h/1080)
            rect=frame[i:i+mask.shape[0],j:j+mask.shape[1],:3]
            a=mask[...,None]*alpha
            rect[:]=np.rint(rect*(1-a)+np.asarray(rgb)*a).astype("u1")

        caption,small,dark=stamps[h]
        stamp(caption,330+d*6*(t-7),120,(248,221,189),1.)
        stamp(small,1200-d*3*(t-7),360,(204,246,249),.85)
        stamp(dark,129,786,(11,13,16),.95)
        count=sum(t>=i+(.25 if i%2 else .75) for i in range(19))
        stamp(digits(h,9986+count),1290,813,(255,227,177),1.)
        return frame

    def inputs(spatial):
        return np.stack([draw(t,720,spatial=spatial) for t in range(20)])
    refs=[draw(7+i/2,1080,truth=True) for i in range(25)]
    regions=dict(scroll6=(np.s_[114:210,240:1152],None),scroll3=(np.s_[354:426,1140:1668],None),
                 fixed=(np.s_[780:840,120:750],None),counter=(np.s_[807:903,1284:1512],None),
                 world=(np.s_[450:750,:],None))
    return scene(args,"ticker"+str(d),refs,["change"]*12,regions,inputs,first=2)


if __name__=="__main__":
    args=options()
    start=pins(args)
    save(args,start,{str(d):animated(args,d) for d in args.directions})
