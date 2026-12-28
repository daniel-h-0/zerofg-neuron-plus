"""Optional Zero Lab 13 worker controls for neighbors.py.

All paths in the directory refer to private host binaries or release
coefficient files. See measurements/RESIZING.md for the layout. The
general builds disable the two exact-size choices in a test copy only.
"""

import hashlib
import subprocess

import numpy as np
import qualify
import specialist_ref

PROGRAMS = (
    "full",
    "general-gpu",
    "worker",
    "general-worker",
    "common",
    "features",
    "general-features",
)


def fingerprints(folder):
    files = [
        *PROGRAMS,
        *(
            f"{name}/{p}"
            for name in ("zerosr15", "zerosr20")
            for p in ("plan.txt", "quant.txt")
        ),
    ]
    return {k: hashlib.sha256((folder / k).read_bytes()).hexdigest() for k in files}


def replay(args, folder, w, h, ow, oh, count, score, jitter=False):
    src = folder / "in.rgba"
    labels = folder / "labels.txt"
    out = folder / "out.rgba"
    root = args.lab13
    expected = count - 7 if jitter else 0
    # The current CPU reference leaves the exact luma stream in gray.
    readings = qualify.replay(
        args,
        folder,
        w,
        h,
        ow,
        oh,
        count,
        score,
        jitter,
        select={"gpu", "npu"},
        expected_locks=expected,
    )
    gray = folder / "gray"
    packets = folder / "replies"
    prefix = "acc_" if jitter else ""
    exact = (w, h) in specialist_ref.RELEASE
    control = (w + 1, h) in specialist_ref.RELEASE

    def play(key, program, layout=None):
        option = prefix + layout + "s=" + str(packets) if layout else "grid=full"
        sharp = 0 if program == "common" and not jitter else 0.2
        result = qualify.run(
            [
                root / program,
                src,
                labels,
                out,
                f"size={w}x{h}",
                f"out={ow}x{oh}",
                f"temporal={int(jitter)}",
                f"sharp={sharp:.2f}",
                option,
            ],
            folder,
        )
        locked = qualify.check_replay(count, jitter, out, ow * oh, result.stdout)
        qualify.check_order(labels.read_text(), result.stdout, jitter)
        if (
            locked != expected
            or f"Grid dispatches or matched responses: {count}"
            not in result.stderr.splitlines()
        ):
            raise ValueError(f"incomplete {program} replay")
        if layout and f"Replayed {count} aligned {layout} frames." not in result.stderr:
            raise ValueError(f"unmatched {program} replies")
        readings[key] = score(out)

    def features(tool):
        with gray.open("rb") as source, packets.open("wb") as dest:
            subprocess.run(
                [root / tool, str(w), str(h), str(ow), str(oh)],
                stdin=source,
                stdout=dest,
                check=True,
            )
        if packets.stat().st_size != count * w * h * 8:
            raise ValueError("incomplete Grid Lite features")

    play("full", "full")
    if exact:
        model = specialist_ref.plan(root / ("zerosr15" if h == 720 else "zerosr20"))
        if model[0] != (w, h):
            raise ValueError("wrong Lab 13 specialist")
        with gray.open("rb") as source, packets.open("wb") as dest:
            specialist_ref.replay(model, source, dest)
    else:
        features("features")
    layout = "residual" if exact else "feature"
    play("npu13", "worker", layout)
    play("same_npu", "common", layout)
    if exact or control:
        play("general_gpu", "general-gpu")
        features("general-features")
        play("general_npu", "general-worker", "feature")
        if control and (
            not np.array_equal(readings["full"], readings["general_gpu"])
            or not np.array_equal(readings["npu13"], readings["general_npu"])
        ):
            raise ValueError("general path differs away from the specialist ratio")
    else:
        readings["general_gpu"] = readings["full"]
        readings["general_npu"] = readings["npu13"]
    return readings
