"""Rebuild the motion head and the independent phase experiment in a private replay.

Only the two shared-knot accumulator variants use this head. Keep the production
tables, single-frame resolver and optional post-motion program untouched.
"""

import argparse
import hashlib
import json
import subprocess
import tempfile
from pathlib import Path

import numpy as np
import readout as r

HERE = Path(__file__).resolve().parent
PHASE = "jsr_acc_phase.frag"
MODES = (
    "r8",
    "constant",
    "display",
    "motion",
    "onset",
    "combined",
    "guarded",
    "detail",
)
RECHECK = ("guarded", "detail")
PHASE_TRIALS = ("onset", "combined", *RECHECK)
SHAPES = {"0.weight": (8, 12), "0.bias": (8,), "2.weight": (4, 8), "2.bias": (4,)}
ONSET = """                // At the start of a pan, camera motion can look like a
                // projection step against the newest frame alone. With
                // steady labels after rest, require older support too.
                bool onset = prior == 0 && !heldBack && state.z > .24 && !sustained;
                if (!gap && (!distinct || onset) && ago[t] < .04 * all && ago[t] < .14 * x[t]) t = prior;"""
PREVIOUS = "                if (!gap && !distinct && ago[t] < .04 * all && ago[t] < .14 * x[t]) t = prior;"


def emit(model):
    weight, bias, out, bo = [
        model[k] for k in ("0.weight", "0.bias", "2.weight", "2.bias")
    ]

    def v(x):
        return "vec4(" + ", ".join(f"{t:.8e}" for t in x) + ")"

    lines = [
        "mediump vec4 movingGates(mediump vec4 g, mediump vec4 h, mediump vec4 i) {",
        "    mediump vec4 o = " + v(bo) + ";",
    ]
    for j in range(0, len(weight), 4):
        lines.append(f"    mediump vec4 a{j} = " + v(bias[j : j + 4]) + ";")
        for i, w in enumerate(weight[j : j + 4].T):
            lines.append(
                f"    a{j} += "
                + v(w)
                + " * "
                + "ghi"[i // 4]
                + "."
                + "xyzw"[i % 4]
                + ";"
            )
        lines.append(f"    a{j} = max(a{j}, vec4(0.));")
        for i in range(4):
            lines.append("    o += " + v(out[:, j + i]) + f" * a{j}." + "xyzw"[i] + ";")
    return "\n".join(lines + ["    return o;", "}"])


BLEND = """
    // Fade continuously with source area, motion and valid history.
    // Keep the R8 hue. Only the unsharpened estimate can recur.
    float usage = smoothstep(.30, .416, area) * (1. - smoothstep(.52, .69, area))
                * smoothstep(.10, .43, f2) * (1. - smoothstep(3., 8., f2))
                * smoothstep(.0, .26, cnt) * support;
    if (usage > 0.) {
        mediump float inv = 1. / (range + 11. / 255.);
        mediump float q = qs.x + qs.y;
        mediump vec4 m = movingGates(
            min(vec4(2.), vec4(trust, warp * 2., q * 2., area * 2.)),
            min(vec4(2.), inv * abs(vec4(d - now.x, d - now.x - bend - res, lap, was))),
            min(vec4(2.), vec4(abs(res) * inv, range * (255. / 128.), abs(bend) * inv, f2 * .30)));
        float alpha = clamp(.765 + .18 * m.x, .36, .92);
        mediump float spatial = clamp(.35 + .45 * m.y, -.25, 1.5);
        mediump float spread = clamp(.48 + .5 * m.z, -.35, 1.65);
        mediump float sharpen = clamp(.18 + .35 * m.w, -.2, 1.);
        float sampleNow = now.x + spatial * (bend + res) + spread * was * q / area;
        sampleNow = clamp(sampleNow, min(B.x, now.x) - .026, max(B.y, now.x) + .026);
        float accumulated = mix(sampleNow, clamp(d, B.x, B.y), alpha);
        luma = mix(luma, accumulated, usage);
        curve = mix(curve, mix(GAIN * lap * area, was, alpha), usage);
        shown.x = mix(shown.x, accumulated + (2. * pc.st.w * alpha + sharpen) * was, usage);
    }
"""


def adapt(mode, frag, weights):
    if mode in ("r8", "onset"):
        return frag
    stub = BLEND
    if mode == "detail":
        # Use the fit's own support ramp and trust bounds. The first
        # study also swept these two calibrations after training.
        stub = r.once(stub, "smoothstep(.0, .26, cnt)", "smoothstep(.12, .82, cnt)")
        stub = r.once(stub, ".765 + .18 * m.x, .36, .92", ".71 + .23 * m.x, .04, .92")
    if mode == "constant":
        start = stub.index("mediump vec4 m")
        end = stub.index("float alpha")
        stub = stub[:start] + "mediump vec4 m = vec4(0.);\n        " + stub[end:]
    else:
        include = '#include "zsr_temporal_weights.glsl"'
        frag = r.once(frag, include, include + "\n" + emit(weights))
    if mode == "display":
        for part in (
            "luma = mix(luma, accumulated, usage);",
            "curve = mix(curve, mix(GAIN * lap * area, was, alpha), usage);",
        ):
            stub = r.once(stub, "        " + part + "\n", "")
    at = "    shown.yz = mix(shown.yz, now.yz, max(direct, 0.));"
    return r.once(frag, at, at + "\n" + stub)


def params(record, key="network"):
    if record["version"] != 1 or set(record[key]) != set(SHAPES):
        raise ValueError("unexpected motion head")
    weights = {}
    for k, shape in SHAPES.items():
        w = np.array(record[key][k], np.float32)
        if w.shape != shape or not np.isfinite(w).all():
            raise ValueError(f"invalid {k}")
        weights[k] = w
    return weights


def sources(mode, record, *, check=True):
    if mode not in MODES:
        raise ValueError("unknown motion trial")
    weights = params(record, "detail" if mode == "detail" else "network")
    out = r.generate("r8")
    out[PHASE] = (r.SOURCE / PHASE).read_text()
    if r.pins(out) != record["source"]["r8"]:
        raise ValueError("changed R8")
    out[r.FRAGMENT] = adapt(mode, out[r.FRAGMENT], weights)
    if mode in PHASE_TRIALS:
        onset = ONSET
        if mode in RECHECK:
            # Preserve decisive single-frame evidence for a skipped
            # picture if the measured shift fits the proposed phase.
            onset = r.once(
                onset,
                "&& !sustained;",
                "&& !sustained\n                          && distance(went, cur(t)) > .15;",
            )
        out[PHASE] = r.once(out[PHASE], PREVIOUS, onset)
    if check and r.pins(out) != record["source"][mode]:
        raise ValueError("changed motion profile")
    return out


def phase(folder, tools, check):
    spv = folder / (PHASE + ".spv")
    subprocess.run([tools / "glslc", "-O", folder / PHASE, "-o", spv], check=True)
    subprocess.run([tools / "spirv-val", "--target-env", "vulkan1.0", spv], check=True)
    raw = spv.read_bytes()
    header = r.compiler().header(PHASE, raw).encode()
    dst = folder / "jsr_acc_phase_frag.h"
    if check and header != dst.read_bytes():
        raise ValueError("changed phase binary or compiler")
    dst.write_bytes(header)
    return hashlib.sha256(raw).hexdigest()


def stage(mode, output, tools, record):
    if output.exists() or output.is_symlink():
        raise FileExistsError(output)
    files = sources(mode, record)
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        root = Path(tmp) / "source"
        modules = r.stage("r8", root, tools)
        folder = root / "compositor"
        (folder / PHASE).write_text((r.SOURCE / PHASE).read_text())
        modules["phase"] = phase(folder, tools, True)
        for file, src in files.items():
            (folder / file).write_text(src)
        if mode not in ("r8", "onset"):
            modules.update(r.build(mode, folder, tools))
        if mode in PHASE_TRIALS:
            modules["phase"] = phase(folder, tools, False)
        if modules != record["shaders"][mode]:
            raise ValueError("different SPIR-V")
        output.mkdir()
        for path in root.iterdir():
            path.rename(output / path.name)
    return modules


def load():
    return json.loads((HERE / "recurrent.json").read_bytes())


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("mode", choices=MODES)
    p.add_argument("output", type=Path)
    p.add_argument("--tools", type=Path, required=True)
    args = p.parse_args()
    print(json.dumps(stage(args.mode, args.output, args.tools, load()), sort_keys=True))
