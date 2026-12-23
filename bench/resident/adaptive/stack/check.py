"""Offline verification of the checked 720p handoff, including a refusal."""
import argparse
import os
from pathlib import Path
import struct
import subprocess
import tempfile

import pair


HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
SR = Path(os.environ.get("ZEROSR", ROOT.parent / "ZeroSR")).resolve()
ADAPTER = SR / "shared_motion/neuron_motion.cpp"
if not ADAPTER.is_file():
    raise SystemExit("Set ZEROSR to a ZeroSR checkout with the mode 69 pair adapter.")


def build(src, exe, *flags):
    subprocess.run([os.getenv("CXX", "g++"), "-std=c++17", "-O3", "-Wall", "-Wextra",
                    "-Werror", "-pthread", "-I", str(ROOT), "-I", str(ADAPTER.parent), *flags, src, "-o", exe], check=True)


def require(cond, why):
    if not cond:
        raise AssertionError(why)


def reject(raw, record, case):
    try:
        pair.check(raw, record, case)
    except ValueError:
        return
    raise AssertionError(f"{case} accepted a damaged record")


def damage(raw, ref):
    a, b = pair.endpoints(raw)
    reject(b + a, ref, "scroll")
    reject(raw[:-1], ref, "scroll")
    reject(raw, ref[:-1], "scroll")
    reject(raw, ref + b"\0", "scroll")
    for off in (0, 4, 8, 12, 16, 20, 24, 28, 32, len(ref)-1):
        # Flip a header byte, a motion component or the unused camera field.
        altered = bytearray(ref)
        altered[off] ^= 4 if off == 16 else 1
        reject(raw, altered, "scroll")


def exercise(d, mode):
    adapter = d / "reference"
    build(ADAPTER, adapter)
    bench = [d / "serial", d / "pool"]
    for n, path in enumerate(bench):
        build(HERE / "profile.cpp", path, f"-DPAIR_POOL={n}")

    refused = accepted = 0
    forward = None
    print("case,first_sha256,second_sha256,flags,record_sha256")
    for case in pair.CASES:
        if case in ("roll", "roll-reverse") and mode < 62:
            continue
        a, b = (pair.frame(case, second) for second in (False, True))
        raw = a + b
        src = d / f"{case}.rgba"
        try:
            src.write_bytes(raw)
            # Modes 70 and 71 change the halfway image only. Check their records
            # against the independent mode 69 estimator on the same input.
            reference_mode = 69 if mode in (70, 71) else mode
            ref = subprocess.run([adapter, str(reference_mode)], input=raw, capture_output=True, check=True).stdout
            flags = pair.check(raw, ref, case)
            if case == "pitch" and mode >= 61:
                # Tight host regression against the analytic inverse.
                # Keep the portable worker check tolerant of rounding.
                errors = pair.pitch_errors(struct.iter_unpack("<4h", ref[32:]))
                require(len(errors) == 590 and errors[len(errors)//2] < .1 and errors[-1] < .3,
                        "inaccurate guide on the pitch fixture")
            if case in ("roll", "roll-reverse"):
                errors = pair.roll_errors(struct.iter_unpack("<4h", ref[32:]), case == "roll-reverse")
                require(len(errors) == 698 and errors[len(errors)//2] < .35 and errors[-1] < .8,
                        f"inaccurate guide on {case}")
                if mode >= 63:
                    require(errors[len(errors)*95//100] < .35 and errors[-1] < .5,
                            f"roll guidance regressed on {case}")
                # Preserve the pair checksums, but replace motion with
                # the guide from the same images in the opposite order.
                if case == "roll":
                    forward = ref
                else:
                    require(forward is not None and ref[20:24] == forward[24:28]
                            and ref[24:28] == forward[20:24],
                            "endpoints did not reverse")
                    reject(raw, ref[:32] + forward[32:], case)
            if case == "uneven":
                require(flags == (4 if mode == 60 else 2), f"mode {mode} lost the 23 px control")
            if case == "scroll":
                damage(raw, ref)
            if case in ("cut", "still"):
                reject(raw, ref[:-1] + b"\1", case)
            print(f"{case},{pair.sha(a)},{pair.sha(b)},{flags},{pair.sha(ref)}", flush=True)
            ids = ref[20:28]
            for factor in (2, 3, 4):
                for tool in bench:
                    root = d / f"{tool.name}-{factor}-{case}"
                    dst, key = root.with_suffix(".rec"), root.with_suffix(".ids")
                    p = subprocess.run([tool, src, key, dst, str(factor), str(mode), "4"],
                                       capture_output=True, text=True)
                    require(key.read_bytes() == ids, f"{case} stale pair ID")
                    if mode == 60 and case == "split" and factor == 3:
                        require(p.returncode == 14 and not dst.exists() and
                                "differs from the canonical record" in p.stderr,
                                f"expected refusal for mode 60, got {p.returncode}: {p.stderr}")
                        refused += 1
                        continue
                    p.check_returncode()
                    require(dst.read_bytes() == ref, f"{case} differs from the reference")
                    accepted += 1
        finally:
            src.unlink(missing_ok=True)
    expected = {60: (34, 2), 61: (36, 0), **{i: (48, 0) for i in range(62, 72)}}[mode]
    require((accepted, refused) == expected, "incomplete schedule matrix")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--mode", type=int, choices=range(60, 72), default=60)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="pair-check-") as scratch:
        exercise(Path(scratch), args.mode)
