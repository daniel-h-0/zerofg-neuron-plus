"""Disjoint footage controls and synthetic moving UI. No media copied into source."""
import subprocess

import numpy as np

from study import H, W, check, options, pins, save, score


def clip(path,second,pairs,skip):
    n=2*pairs+1
    if path.suffix.lower()==".rgba":
        check(second==skip==0, "raw starts at zero")
        raw=np.memmap(path,mode="r",dtype="u1").reshape(-1,H,W,4)[:n]
    else:
        cmd=["ffmpeg","-nostdin","-loglevel","error","-ss",str(second),"-threads","3","-i",str(path),
             "-frames:v",str(n),"-vf",f"trim=start_frame={skip},setpts=PTS-STARTPTS,scale=1920:1080:flags=area",
             "-fps_mode","passthrough","-pix_fmt","rgba","-f","rawvideo","-"]
        buf=subprocess.run(cmd,capture_output=True,check=True,timeout=90).stdout
        raw=np.frombuffer(buf,"u1").reshape(-1,H,W,4)
    check(len(raw)==n,"truncated video")
    changes=[float(np.abs(a[::4,::4,:3].astype("i2")-b[::4,::4,:3]).mean()) for a,b in zip(raw,raw[1:])]
    return raw,changes


def footage(args,second,pairs,skip=0):
    raw,changes=clip(args.clip,second,pairs,skip)
    # Do not silently replace duplicated sequences with more favorable material.
    if min(changes)<.1 or max(changes)>55:
        return dict(excluded=True,changes=changes)
    boxes={"center":(np.s_[180:900,400:1520],None)}
    data=score(args,np.ascontiguousarray(raw[::2]),raw,["motion"]*pairs,boxes)
    data["changes"]=changes
    return {"native":data}


if __name__=="__main__":
    args=options()
    start=pins(args)
    check(args.clip is not None and args.sources==["native"],"need native clip")
    if args.clip.suffix.lower()==".rgba":
        data={"development":footage(args,0,31)}
    else:
        # Chosen by adjacent source luma variation alone, before scoring any predictions.
        data={f"{t}+{skip}":footage(args,t,12,skip) for t,skip in ((165,34),(512,31))}
    save(args,start,data)
