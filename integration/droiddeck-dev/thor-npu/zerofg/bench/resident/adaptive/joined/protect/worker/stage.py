"""Make two new local OutputRoots from one replay kit. No device actions."""
import argparse
import hashlib
from pathlib import Path
import shutil
from check_elf import check

WORKER="neuron_fg/1080/libresident_skel.so"
PROBES=("turnip_replay","pair_probe")
SYMMETRIC="e909c55fb9b052534a24f79c02c9d5b7f7386fc5eb717f0cdaf9eb00d5f5493f"
COMMON=("neuron_fg/owner1080","npu_sr/zsr_npud","replay/libc++_shared.so",
        *("native/build/adrenotools/src/hook/"+name for name in
          ("libmain_hook.so","libhook_impl.so","libkgsl_priority_hook.so")))


def digest(path):
    with path.open("rb") as src:
        return hashlib.file_digest(src,"sha256").hexdigest()


def stage(paired,kit,probes,out,symmetric=False):
    check(paired)
    src={name:kit/name for name in COMMON}
    src.update({name:probes/name for name in PROBES})
    if symmetric:
        graph="npu_sr/ctx/zerosr15_opt3.ctx"
        src[graph]=kit/graph
    hashes={name:digest(path) for name,path in src.items()}
    if symmetric and hashes[graph]!=SYMMETRIC:
        raise ValueError("unexpected SR graph for the paired comparison")
    if b"sequence=%zu first=%d grid_bits=%u" not in src["turnip_replay"].read_bytes():
        raise ValueError("use a replay with sequence readback")
    out.mkdir()
    manifest=[]
    for arm in ("A","B"):
        for name,path in {**src,WORKER:paired/arm/WORKER}.items():
            target=out/arm/name
            target.parent.mkdir(parents=True,exist_ok=True)
            shutil.copyfile(path,target)
            actual=digest(target)
            if actual!=(digest(path) if name==WORKER else hashes[name]):
                raise ValueError("copy or source changed "+name)
            manifest.append(f"{actual}  {arm}/{name}\n")
    check(out)
    (out/"SHA256SUMS").write_text("".join(manifest),encoding="ascii",newline="\n")


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    for field in ("paired","kit","output"):
        p.add_argument(field,type=Path)
    p.add_argument("--probes",type=Path,help="directory of rebuilt suite executables")
    p.add_argument("--symmetric",action="store_true",help="stage the verified E909C55F context")
    args=p.parse_args()
    stage(args.paired,args.kit,args.probes or args.kit,args.output,args.symmetric)
