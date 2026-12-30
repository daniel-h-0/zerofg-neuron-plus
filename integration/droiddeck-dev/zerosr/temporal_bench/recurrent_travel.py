"""Rebuild the 1.5x pan experiment with a frame-wide estimate of flow agreement.

The extra phase texel belongs to the staged replay only. Preserve the seven
original texels, including the vote counts used for replay diagnostics.
"""

import argparse
import hashlib
import json
import subprocess
import tempfile
from pathlib import Path

import recurrent as m

r = m.r
SMOOTH = ("cycle", "firm", "balanced")
MODES = ("travel", "narrow", *SMOOTH)
QUAD = "jsr_acc_quad.vert"
PASS = "jsr_acc.h"
PINS = Path(__file__).with_suffix(".json")


def phase(src):
    src = r.once(
        src,
        "    float rest = 0.;",
        """    vec2 driftSum = vec2(0.);
    float squared = 0., distanceSum = 0., valid = 0.;
    float rest = 0.;""",
    )
    src = r.once(
        src,
        "if (f.w > 4e-3) { asked++;",
        """if (f.w > 4e-3) {
                vec2 vector = clamp(f.xy, vec2(-4.), vec2(4.));
                driftSum += vector;
                squared += dot(vector, vector);
                distanceSum += length(vector);
                valid++;
                asked++;""",
    )
    src = r.once(
        src,
        "    o = at.x == 3 ?",
        """    vec2 meanFlow = driftSum / max(valid, 1.);
    float spread = max(0., squared / max(valid, 1.) - dot(meanFlow, meanFlow));
    float coherence = length(driftSum) / max(distanceSum, 1.);
    o = at.x == 7 ? vec4(meanFlow, spread, coherence)
      : at.x == 3 ?""",
    )
    return src


def quad(q):
    return r.once(
        q,
        "void main() {",
        """layout(location = 5) flat out vec4 travel;
void main() {
    vec4 v = texelFetch(u_phase, ivec2(7, 0), 0);
    float same = smoothstep(.45, .81, v.w) * (1. - smoothstep(.9, 2.4, v.z));
    travel = vec4(v.xy, v.z, same * smoothstep(.25, .65, length(v.xy)));""",
    )


def fragment(f, mode):
    f = r.once(
        f,
        "layout(location = 4) in float noise;",
        """layout(location = 4) in float noise;
layout(location = 5) flat in vec4 travel;""",
    )
    f = r.once(
        f,
        "    if (usage > 0.) {",
        """    usage *= travel.w;
    if (usage > 0.) {""",
    )
    at = "    mediump vec4 B = texelFetch(u_box, cell, 0);"
    correction = """    vec2 off = round(F) - F;
    float agree = 1. - smoothstep(.30, .90, distance(F, travel.xy));
    F += off * (1. - smoothstep(.055, .32, abs(off))) * (.96 * moving * agree * smoothstep(.03, .10, B.w));"""
    if mode in SMOOTH:
        correction = """    vec2 target = travel.xy;
    float distanceToGrid = length(target - round(target));
    float whole = 1. - smoothstep(.045, .15, distanceToGrid);
    float agree = 1. - smoothstep(.12, .44, distance(F, target));
    float flowTrust = moving * agree * smoothstep(.03, .10, B.w);

    F = mix(F, round(target), flowTrust * .89 * whole);"""
        f = r.once(f, "usage *= travel.w;", "usage *= travel.w * mix(.62, 1., whole);")
    f = r.once(
        f,
        at,
        at
        + """
    float ratio = (pc.size.x / pc.size.z) * (pc.size.y / pc.size.w);
    float moving = travel.w * smoothstep(.30, .416, ratio) * (1. - smoothstep(.52, .69, ratio));
"""
        + correction,
    )
    return f


def sources(mode, record, *, check=True):
    if mode not in MODES:
        raise ValueError("unknown flow profile")
    out = m.sources("detail", m.load())
    out[QUAD] = quad((r.SOURCE / QUAD).read_text())
    out[PASS] = r.once(
        (r.SOURCE / PASS).read_text(),
        "ACC_OUT(&t->f.phase[b], 7, 1",
        "ACC_OUT(&t->f.phase[b], 8, 1",
    )
    out[m.PHASE] = phase(out[m.PHASE])
    if mode in SMOOTH:
        out[m.PHASE] = r.once(
            out[m.PHASE],
            "    o = at.x == 7 ?",
            """    // Filter the scene translation over the phase cycle. Start
    // again on a change in direction or loss of scene agreement.
    if (at.x == 7 && pc.st.y < 7.5 && !onHold && t == prior) {
        vec4 prev = texelFetch(u_was, ivec2(7, 0), 0);
        float retain = smoothstep(.55, .89, min(prev.w, coherence))
            * (1. - smoothstep(.42, .85, distance(prev.xy, meanFlow)));
        meanFlow = mix(meanFlow, prev.xy, .72 * retain);
    }
    o = at.x == 7 ?""",
        )
    f = fragment(out[r.FRAGMENT], mode)
    f = r.once(f, ".71 + .23 * m.x, .04, .92", ".738 + .20 * m.x, .21, .92")
    if mode != "travel":
        for x in ("area", "ratio"):
            f = r.once(f, f"smoothstep(.52, .69, {x})", f"smoothstep(.48, .55, {x})")
    if mode == "firm":
        # Faster ramp after lost support. Make the prior more persistent
        # while leaving accepted motion and the learned gains unchanged.
        f = r.once(f, ".738 + .20 * m.x, .21, .92", ".785 + .17 * m.x, .34, .92")
        f = r.once(f, "smoothstep(.12, .82, cnt)", "smoothstep(.0, .26, cnt)")
        f = r.once(f, "mix(.62, 1., whole)", "mix(.83, 1., whole)")
    elif mode == "balanced":
        f = r.once(f, ".738 + .20 * m.x, .21, .92", ".763 + .184 * m.x, .28, .92")
        f = r.once(f, "smoothstep(.12, .82, cnt)", "smoothstep(.06, .46, cnt)")
        f = r.once(f, "mix(.62, 1., whole)", "mix(.745, 1., whole)")
    out[r.FRAGMENT] = f
    if check and r.pins(out) != record[mode]["source"]:
        raise ValueError("changed flow source")
    return out


def compile_files(mode, folder, tools, files):
    for name, data in files.items():
        (folder / name).write_text(data)
    binary = folder / "quad.spv"
    subprocess.run([tools / "glslc", "-O", folder / QUAD, "-o", binary], check=True)
    subprocess.run(
        [tools / "spirv-val", "--target-env", "vulkan1.0", binary], check=True
    )
    raw = binary.read_bytes()
    (folder / "jsr_acc_quad_vert.h").write_text(r.compiler().header(QUAD, raw))
    return {
        "quad": hashlib.sha256(raw).hexdigest(),
        "phase": m.phase(folder, tools, False),
        **r.build(mode, folder, tools),
    }


def stage(mode, output, tools):
    if output.exists() or output.is_symlink():
        raise FileExistsError(output)
    record = json.loads(PINS.read_bytes())
    files = sources(mode, record)
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        t = Path(tmp) / "trial"
        m.stage("detail", t, tools, m.load())
        hashes = compile_files(mode, t / "compositor", tools, files)
        if hashes != record[mode]["shaders"]:
            raise ValueError("flow shader mismatch")
        output.mkdir()
        for f in t.iterdir():
            f.rename(output / f.name)
    return hashes


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("mode", choices=MODES)
    p.add_argument("output", type=Path)
    p.add_argument("--tools", type=Path, required=True)
    args = p.parse_args()
    print(json.dumps(stage(args.mode, args.output, args.tools), sort_keys=True))
