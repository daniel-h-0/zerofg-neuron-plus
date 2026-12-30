"""Stage Crest on Glide with bounded recovery and a display-only detail network."""

import argparse
import json
import tempfile
from pathlib import Path

import numpy as np
import recurrent_glide as glide

base = glide.base
once = base.r.once
RECORD = Path(__file__).with_suffix(".json")

# The unused channels of the ninth texel hold a signed interval count
# and a velocity. Positive counts indicate consecutive repeats. Negative
# counts bound the lifetime of velocity captured before a phase change.
STATE = """    vec4 track = vec4(0.);
    vec4 lastFlow = vec4(0.);
    if (pc.cfg.w > .5 && pc.st.y < .5) {
        track = texelFetch(u_was, ivec2(8, 0), 0);
        lastFlow = texelFetch(u_was, ivec2(7, 0), 0);
    }
    vec2 saved = track.zw;
    float chain = min(0.,track.y+1.);
    bool repeat = false;
"""

# Only override the existing vote for coherent motion. A release can
# follow either a catch-up jump or a permanently delayed queue. Weak
# pre-stall velocity needs separate evidence before using the repeat
# count as a jump distance. Do not infer four steps from a clipped
# three-step pan near the optical flow search limit.
RECOVERY = """            if (repeat) { t = rep; older = false; onHold = true; quiet = false; }
            // A fresh gap after a correction can be hidden by its cooldown.
            // Predict the four displacements from the pre-gap velocity,
            // accounting for the different projection on each hypothesis.
            if (!gap && pc.st.y < .5 && continuous && changed >= 20. && valid >= 8. && all > 96.) {
                vec2 raw = driftSum / valid;
                vec2 ratio = pc.size.xy / pc.size.zw;
                bool recent = track.y < -.5;
                bool releasing = track.y > .5;
                vec2 step = recent || releasing ? track.zw : lastFlow.xy;
                float spread = max(0., squared / valid - dot(raw, raw));
                float speed = length(step);
                float steady = length((raw - step) * ratio);
                float cost = steady;
                int lead = prior;
                vec2 picked = step;
                for (int s=1; s<4; s++) {
                    int h = (prior+s)&3;
                    vec2 shift = (cur(h) - cur(prior)) / ratio;
                    vec2 expect = clamp(float(s+1)*step + shift, vec2(-4.), vec2(4.));
                    float e = length((raw - expect)*ratio);
                    if (releasing && abs(float(s)-track.y) < .5) e *= .41;
                    e += .026 * float(s);
                    if (e < cost) {
                        cost = e; lead = h; picked = (raw-shift) / float(s+1);
                    }
                }
                bool known = recent || releasing || (lastFlow.w > .82 && lastFlow.z < .8);
                bool following = recent || releasing;
                bool believable = known && speed > .19 && spread < 3.5;
                bool newer = (lead != prior && cost < min(releasing ? .70 : .47, .66*steady) && steady > .26);
                if (releasing && track.y >= 1.5 && speed > .19) chain = -4.;
                if (releasing && track.y >= 2. && track.y < 3.5 && speed < .19 &&
                    (length(raw) > 1.45 || (length(raw) < .30 && now[prior] < .24*all))) {
                    lead = (prior + int(track.y)) & 3;
                    picked = (raw-(cur(lead)-cur(prior))/ratio) / (1.+track.y);
                    newer = true; believable = true;
                }
                if (releasing && length(raw) > 2.4 && track.y > 1.5 && track.y < 3.5 && steady > .8) {
                    lead = (prior + int(track.y)) & 3;
                    picked = (raw-(cur(lead)-cur(prior))/ratio) / (1.+track.y);
                    newer = true; believable = true;
                }
                if (believable && newer && (following || (lead == t) ||
                        (prior == 0 && t == prior && speed < 1.22 && cost < .30 && steady > .97 && length(raw) > 1.6 &&
                         lead == ((prior+3)&3) && lastFlow.w > .9))) {
                    if (following || own < .1*all || now[lead] > .22*all) {
                        t = lead; older = false; chain = releasing ? 0. : -5.;
                        saved = mix(step, picked, releasing && speed < .19 ? 1. : .22);
                    }
                } else if (following && believable && steady < .28 && ago[t] < .12*all) {
                    t = prior; older = false;
                }
                if (releasing && track.y > 3.5 && prior == 0 && length(raw) < 1.25) {
                    t = prior; older = false;
                }
                if (!releasing && chain == 0. && t != prior && !older && known && speed > .22 && length(raw) > .22) {
                    chain = -4.; saved = step;
                }
            }
"""

# After four holds the expected projection wraps. Stop extending the
# streak from luma equality alone, e.g. when the scene goes blank.
REPEAT = """    if (repeat) {
        onHold = true; t = rep; quiet = false; jump = vec2(0.);
        sum = vec4(-COOL);
    }
    if (onHold && track.y >= 4.) {
        onHold = false; t = prior; quiet = true;
    }
    if (onHold) {
        chain = min(8., max(track.y,0.)+1.);
        if (track.y == 0.) saved = lastFlow.w > .68 && lastFlow.z < .9 ? lastFlow.xy : vec2(0.);
    }
"""


def phase(p):
    p = once(p, "    bool doubt = false;", STATE + "    bool doubt = false;")
    # A repeated texture can remove the remaining votes entirely.
    # Check the luma pair before the minimum-vote test.
    marker = "        if (all > 32.) {"
    p = once(
        p,
        marker,
        "        repeat = pc.cfg.w > .5 && pc.st.y < .5 && track.y > .5 && changed == 0.;\n"
        + marker,
    )
    p = once(
        p,
        "&& changed == 0. && now[prior] < .11 * all;",
        "&& changed == 0. && (now[prior] < .11 * all || stood > .58 * all);",
    )
    vote = "            if (t != prior) { sum = vec4(-COOL);"
    p = once(p, vote, RECOVERY + vote)
    end = "    // Renew for another 16 decisions"
    p = once(p, end, REPEAT + end)
    return once(
        p, "at.x == 8 ? vec4(confidence)", "at.x == 8 ? vec4(confidence,chain,saved)"
    )


def shader(model):
    """Apply context-dependent gains to signed luminance differences.

    Keep the hidden layer and 16 gains in groups of four. Only the gain
    network has biases, so a zero detail vector gives exactly zero lift.
    """
    a, ab, b, bb = [
        np.asarray(model[k]) for k in ["0.weight", "0.bias", "2.weight", "2.bias"]
    ]
    if any(
        x.shape != shape or not np.isfinite(x).all()
        for x, shape in zip(
            (a, ab, b, bb), ((12, 16), (12,), (16, 12), (16,)), strict=True
        )
    ):
        raise ValueError("invalid Crest weights")

    def vec(t):
        return "vec4(" + ", ".join(f"{x:.8e}" for x in t) + ")"

    code = []

    def put(line):
        code.append("        " + line)

    for j in range(len(ab) // 4):
        r = slice(j * 4, j * 4 + 4)
        put(f"mediump vec4 ridge{j} = {vec(ab[r])};")
        for i in range(16):
            put(f"ridge{j} += {vec(a[r, i])} * ctx{i // 4}[{i % 4}];")
        put(f"ridge{j} = max(ridge{j}, vec4(0.));")
    put("mediump float delta = 0.;")
    for i in range(4):
        r = slice(i * 4, i * 4 + 4)
        put(f"mediump vec4 gain{i} = {vec(bb[r])};")
        for j in range(len(ab)):
            put(f"gain{i} += {vec(b[r, j])} * ridge{j // 4}[{j % 4}];")
        put(f"delta += dot(gain{i}, val{i});")
    return "\n".join(code)


# Reuse the existing cubic reconstruction taps while still in scope.
CAPTURE = """            ridge = vec4(px-.5*(ax+bx),px-.5*(ay+by),cubic-M,px-M);
            lobes = vec4(bx-ax,by-ay,dx.g,dy.g);"""

DISPLAY = """
    if (usage * portion > 0. && range > 3. / 255.) {
        mediump float normed = 1. / (range + .04);
        mediump vec4 val0 = vec4(res,bend,lap,was);
        mediump vec4 val1 = vec4(now.x-shown.x,M-shown.x,ridge.x+ridge.y,ridge.z);
        mediump vec4 val2 = vec4(ridge.w,curve,now.x-.5*(B.x+B.y),b-now.x);
        mediump vec2 grad = vec2(left.g-right.g,up.g-down.g);
        mediump vec4 val3 = vec4(dot(lobes.zw,qs), dot(ridge.xy,qh), dot((fs-.5)*qs,grad), dot((fh-.5)*qh,lobes.xy));
        mediump vec4 ctx0 = vec4(qs.x+qs.y,qh.x+qh.y,travel.z,trust);
        mediump vec4 ctx1 = min(vec4(2.), vec4(f2*.5,range*3.,abs(val1.x)*normed*4.,abs(lap)*normed*2.));
        mediump vec4 ctx2 = min(vec4(2.),abs(vec4(was*3.,res*6.,val1.y*5.,val1.z))*normed);
        mediump vec4 ctx3 = clamp(vec4((area-.44)*8.,portion,abs(grad)*normed),vec4(-1.),vec4(2.));
@FIT@
        shown.x += clamp(delta,-11./255.,11./255.) * usage * portion * clamp((range*255.-3.)/12.,0.,1.);
    }"""


def fragment(f, w):
    anchor = "    if (usage > 0.) {"
    f = once(f, anchor, "    vec4 ridge = vec4(0.), lobes = vec4(0.);\n" + anchor)
    anchor = "            d = mix(d, cubic, .94 * portion);"
    f = once(f, anchor, anchor + "\n" + CAPTURE)
    anchor = "    shown.x -= .1 * (1. - detail) * lap;"
    return once(f, anchor, anchor + DISPLAY.replace("@FIT@", shader(w)))


def sources(record, *, check=True):
    files = glide.sources(json.loads(glide.RECORD.read_bytes()))
    files[base.m.PHASE] = phase(files[base.m.PHASE])
    files[base.r.FRAGMENT] = fragment(files[base.r.FRAGMENT], record["network"])
    if check and base.r.pins(files) != record["source"]:
        raise ValueError("changed Crest replay")
    return files


def stage(output, tools):
    if output.exists() or output.is_symlink():
        raise FileExistsError(output)
    record = json.loads(RECORD.read_bytes())
    files = sources(record)
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        t = Path(tmp) / "trial"
        glide.stage(t, tools)
        hashes = base.compile_files("crest", t / "compositor", tools, files)
        if hashes != record["shaders"]:
            raise ValueError("changed Crest shaders")
        output.mkdir()
        for f in t.iterdir():
            f.rename(output / f.name)
    return hashes


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("output", type=Path)
    p.add_argument("--tools", type=Path, required=True)
    args = p.parse_args()
    print(json.dumps(stage(args.output, args.tools), sort_keys=True))
