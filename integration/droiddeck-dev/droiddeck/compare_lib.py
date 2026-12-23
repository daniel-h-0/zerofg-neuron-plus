"""Hold a rebuilt libdroiddeckwayland.so against the one DroidDeck's own build has, before it takes that one's place.

DroidDeck's preview builds keep one version name and code while their native interface moves (2026-12-03: the build
on the Thor said 0.7.11 code 20 and had a JNI function the 0.7.11 tag's source has not), so a version check says
nothing. This reads the two libraries themselves:

  * every exported name of the reference that is not a C++ template instance must be exported by the candidate
    (the Java side calls the JNI ones by name; a missing one is a crash at that call);
  * what the candidate exports beyond that may only be the NPU mode's own functions;
  * the two need the same libraries;
  * every C++ runtime symbol the candidate imports must be exported by the libc++_shared.so it will load beside
    (the candidate may be built with another NDK than the app).

    compare_lib.py --nm <llvm-nm> --readelf <llvm-readelf> --reference <the app's .so> --candidate <ours>
                   [--runtime <the app's libc++_shared.so>] [--stock]      (--stock: the candidate has no NPU mode)
    compare_lib.py --from-apk <DroidDeck.apk> --out <folder>               (only unpacks the two libraries there, and the Wayland one to link with)

Exit 0 and one line when the candidate can take the reference's place; 1 and the reasons when not.
"""
from __future__ import annotations

import argparse
import re
import subprocess
import sys
import zipfile
from pathlib import Path

OURS = re.compile(r"^(lsfg_npu_[a-z0-9_]+|Java_com_droiddeck_launcher_wayland_WaylandCompositor_native(SetNeuralUpscaler|NeuralUpscalerStatus)|vkp_framegen_(late_real|presented_queued|upscale_late|queue_[a-z]+)|vkp_effects_(light_upscaler|retire_generated_sources)|sc_layer_generated_(drop|fd|pump)|vkp_pass_(begin_queued|take_done)|vkp_inputs_(gate|through)|vkp_queue_settle)$")
RUNTIME = re.compile(r"^(_ZNSt|_ZNKSt|_ZSt|_ZT[IVS]|_Zn[wa]|_Zd[la]|__cxa_|__gxx_|_Unwind_)")
FROM_LIBC = {"__cxa_atexit", "__cxa_finalize", "__cxa_thread_atexit_impl"}   # bionic's own, not the C++ runtime's
LIBS = ("libdroiddeckwayland.so", "libc++_shared.so")
WAYLAND = "libwayland-server.so"   # DroidDeck builds it since #4666; before that its source held a finished one


def names(nm: str, path: Path, defined: bool) -> set:
    out = subprocess.run([nm, "-D", "--defined-only" if defined else "--undefined-only", str(path)], capture_output=True, text=True, check=True).stdout
    return {line.split()[-1].split("@")[0] for line in out.splitlines() if line.strip()}


def needed(readelf: str, path: Path) -> list:
    out = subprocess.run([readelf, "-d", str(path)], capture_output=True, text=True, check=True).stdout
    return sorted(re.findall(r"\(NEEDED\)\s+Shared library: \[([^\]]+)\]", out))


def plain(symbols: set) -> set:
    """Exported names that are an interface: everything but C++ (whose inline instances differ from one compiler to the next)."""
    return {s for s in symbols if not s.startswith("_Z")}


def compare(nm: str, readelf: str, reference: Path, candidate: Path, runtime: Path | None, stock: bool) -> list:
    problems = []
    ref, cand = plain(names(nm, reference, True)), plain(names(nm, candidate, True))
    missing = sorted(ref - cand)
    if missing:
        jni = [s for s in missing if s.startswith("Java_") or s == "JNI_OnLoad"]
        problems.append(f"{len(missing)} exported name(s) of the app's library are not in ours ({len(jni)} of them JNI: the app would crash calling them): " + ", ".join(missing[:12]) + (" ..." if len(missing) > 12 else ""))
    extra = sorted(cand - ref)
    unknown = [s for s in extra if stock or not OURS.match(s)]
    if unknown:
        problems.append(f"{len(unknown)} exported name(s) of ours are neither the app's nor the NPU mode's (built from another commit?): " + ", ".join(unknown[:12]) + (" ..." if len(unknown) > 12 else ""))
    if not stock and not any(OURS.match(s) for s in extra):
        problems.append("ours has none of the NPU mode's functions: it is not the NPU build")
    a, b = needed(readelf, reference), needed(readelf, candidate)
    if a != b:
        problems.append(f"needed libraries differ: the app's {a}, ours {b}")
    if runtime is not None:
        have = names(nm, runtime, True)
        want = {s for s in names(nm, candidate, False) if RUNTIME.match(s) and s not in FROM_LIBC}
        gone = sorted(want - have)
        if gone:
            problems.append(f"{len(gone)} C++ runtime symbol(s) ours imports are not in the app's libc++_shared.so: " + ", ".join(gone[:8]) + (" ..." if len(gone) > 8 else ""))
    return problems


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--nm")
    ap.add_argument("--readelf")
    ap.add_argument("--reference", type=Path)
    ap.add_argument("--candidate", type=Path)
    ap.add_argument("--runtime", type=Path)
    ap.add_argument("--stock", action="store_true")
    ap.add_argument("--from-apk", type=Path)
    ap.add_argument("--out", type=Path)
    a = ap.parse_args()
    if a.from_apk:
        if not a.out:
            ap.error("--from-apk needs --out")
        a.out.mkdir(parents=True, exist_ok=True)
        with zipfile.ZipFile(a.from_apk) as z:
            for lib in (*LIBS, WAYLAND):
                (a.out / lib).write_bytes(z.read(f"lib/arm64-v8a/{lib}"))   # (named members only: nothing of the archive chooses a path)
        print(f"unpacked {', '.join((*LIBS, WAYLAND))} to {a.out}")
        return 0
    if not (a.nm and a.readelf and a.reference and a.candidate):
        ap.error("--nm, --readelf, --reference and --candidate are needed")
    problems = compare(a.nm, a.readelf, a.reference, a.candidate, a.runtime, a.stock)
    if problems:
        print(f"NOT interchangeable: {a.candidate.name} against {a.reference}")
        for p in problems:
            print("  - " + p)
        return 1
    print(f"interchangeable: {a.candidate.name} exports every name of the app's own library{'' if a.stock else ' plus the NPU mode' }, needs the same libraries"
          + (", and its C++ runtime imports are all in the app's libc++_shared.so" if a.runtime else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())
