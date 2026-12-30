"""Stage fractional reconstruction and missing-picture recovery on top of Balanced.

This replay adds one private phase texel. Production shader layouts and
weights, single-frame inference and the optional post pass stay unchanged.
"""

import argparse
import json
import tempfile
from pathlib import Path

import recurrent_travel as base

RECORD = Path(__file__).with_suffix(".json")
CONTROLS = ("constant", "prior_filter", "original")
once = base.r.once

RECOVER = """            // Work in source pixels like cur() and old(). Compare the
            // observed translation against two or three intervals of
            // motion plus the corresponding change of jitter. Leave
            // explicit label gaps, repeats and tiny voting regions alone.
            if (continuous && !gap && !onHold && pc.st.y < .5 && changed >= 20.
                && valid >= 10. && all > 96.) {
                vec4 last = texelFetch(u_was, ivec2(7, 0), 0);
                vec2 scale = pc.size.xy / pc.size.zw;
                vec2 raw = driftSum / valid;
                vec2 stepNow = raw * scale;
                vec2 stepWas = last.xy * scale;
                float variance = max(0., squared / valid - dot(raw, raw));
                int nextPhase = (prior + 1) & 3;
                vec2 advance = cur(nextPhase) - cur(prior);
                vec2 slip = old(nextPhase) - old(prior);
                float steady = distance(stepNow, stepWas);
                float skipCost = distance(stepNow - advance, 2. * stepWas);
                // If the last picture was already misregistered, correct
                // both ends of this interval before checking continuity.
                vec2 recovered = stepNow - advance + slip;
                vec2 earlier = stepWas - slip;
                float late = min(distance(recovered, .5 * earlier), distance(recovered, earlier));
                bool pan = variance < .65 && last.z < .70;
                if (pan && heldBack && state.z > .24 && now[t] < .60 * all && state.y < 1.5
                    && distance(stepNow, advance) > .095 && ago[t] < .04 * all) {
                    t = prior; older = false;
                }
                int doublePhase = (prior + 2) & 3;
                float doubleCost = distance(stepNow - (cur(doublePhase) - cur(prior)), 3. * stepWas);
                bool one = skipCost < doubleCost;
                float best = one ? skipCost : doubleCost;
                bool prediction = last.z < .90 && state.y < 1.5 && last.w > .76 &&
                    length(stepWas) > .23 && own < .10 * all && variance < 4.0 && length(stepNow) > .22;
                // Do not infer two skips if the older frame directly
                // supports a single slip. Resolve that late match below.
                if (prediction && steady > .36 && best < min(.34 * steady + .06, one ? .38 : .53)
                    && (one || (skipCost > best && ago[nextPhase] < .10 * all)) && (heldBack || prior == 0)) {
                    t = one ? nextPhase : doublePhase; older = false;
                } else if (pan && steady > .84 && late < .42
                    && (ago[nextPhase] > .085 * all || (late < .19 && heldBack) || (steady > 1.38 && last.w > .93))
                    && own < .08 * all && length(recovered) < 1.5) {
                    t = nextPhase; older = true;
                }
            }
"""

FILTER = """        // A weak near-zero observation can interrupt a coherent slow
        // pan. Coast briefly, only on a previously supported fraction.
        // Losing speed also reduces retention on the following draw.
        float wasReliable = texelFetch(u_was, ivec2(8, 0), 0).x;
        float weak = wasReliable * smoothstep(.84, .96, prev.w)
            * (1. - smoothstep(.11, .29, length(meanFlow)))
            * (1. - smoothstep(.58, .76, length(prev.xy)));
        retain *= smoothstep(.19, .39, length(prev.xy));
        retain = max(retain, weak);
        coherence = mix(coherence, prev.w, .70 * weak);
        confidence = wasReliable * retain;
        meanFlow = mix(meanFlow, prev.xy, mix(.72, .88, confidence) * retain);
    }
    // Require more displacement to enter when tiles disagree. Ignore
    // small perpendicular errors on an otherwise integer pan. Relax
    // the threshold only while that same translation remains coherent.
    vec2 whole = round(meanFlow);
    float fraction = length(meanFlow - whole);
    float along = abs(dot(meanFlow - whole, whole)) / max(1., length(whole));
    float barrier = .17 + .10 * smoothstep(.09, .146, spread);
    float onset = smoothstep(barrier, barrier + .05, fraction)
                * max(smoothstep(.045, .11, along), smoothstep(.175, .31, fraction) * float(length(whole) < .5)
                    + smoothstep(.305, .42, fraction) * float(length(whole) >= .5));
    confidence = max(onset, confidence * smoothstep(.07, .16, fraction));
    o = at.x == 8 ? vec4(confidence) : at.x == 7 ?"""


def phase(p):
    commit = "            if (t != prior) { sum = vec4(-COOL);"
    p = once(p, commit, RECOVER + commit)
    p = once(
        p,
        "    if (at.x == 7 && pc.st.y",
        "    float confidence = 0.;\n    if (at.x >= 7 && pc.st.y",
    )
    return once(
        p,
        """        meanFlow = mix(meanFlow, prev.xy, .72 * retain);
    }
    o = at.x == 7 ?""",
        FILTER,
    )


def quad(q):
    q = once(
        q,
        "void main() {",
        "layout(location = 6) flat out float portion;\nvoid main() {",
    )
    return once(
        q,
        "    travel = vec4(v.xy, v.z, same * smoothstep(.25, .65, length(v.xy)));",
        """    float part = texelFetch(u_phase, ivec2(8, 0), 0).x;
    travel = vec4(v.xy, abs(texelFetch(u_phase, ivec2(5, 0), 0).w),
                  same * mix(smoothstep(.25, .65, length(v.xy)), smoothstep(.13, .4, length(v.xy)), part));
    portion = part;""",
    )


GAINS = """        alpha = mix(alpha, clamp(.616 + .10 * fm.x, .506, .78), portion);
        spatial = mix(spatial, clamp(.70 + .45 * fm.y, -.25, 1.7), portion);
        spread = mix(spread, clamp(.50 + .50 * fm.z, -.35, 1.65), portion);
        sharpen = mix(sharpen, clamp(.27 + .36 * fm.w, -.2, 1.3), portion);
        // Strong agreement with older observations permits a more
        // responsive update and extra local contrast.
        float validDetail = portion * smoothstep(.44, .61, travel.z);
        alpha = mix(alpha, clamp(.615 + .145 * fm.x, .42, .79), validDetail * .82);
        spatial += .26 * validDetail;
        spread += .21 * validDetail;
        sharpen += .16 * validDetail;
"""

CUBIC = """        // Five bilinear reads approximate separable Catmull-Rom.
        // Merge the two central weights per axis, omit corners, and
        // subtract the outer lobes relative to the center to preserve DC.
        vec2 base = uh - fh * kh;
        vec2 tap = .5 * qh;
        vec2 tex = base + kh * fh * (.5 + fh * (2. - 1.5 * fh)) / (1. + tap);
        vec2 lo = tap * (1. - fh), hi = tap * fh;
        float px = textureLod(u_hist, tex, 0.).x;
        float ax = textureLod(u_hist, vec2(base.x - kh.x, tex.y), 0.).x;
        float bx = textureLod(u_hist, vec2(base.x + 2. * kh.x, tex.y), 0.).x;
        float ay = textureLod(u_hist, vec2(tex.x, base.y - kh.y), 0.).x;
        float by = textureLod(u_hist, vec2(tex.x, base.y + 2. * kh.y), 0.).x;
        float cubic = px + dot(vec2(px - ax, px - ay), lo) + dot(vec2(px - bx, px - by), hi);
        d = mix(d, cubic, .94 * portion);
"""


def fragment(f, weights):
    at = "layout(location = 5) flat in vec4 travel;"
    f = once(f, at, at + "\nlayout(location = 6) flat in float portion;")
    fn = once(base.m.emit(weights), "movingGates(", "fractionGates(")
    f = once(
        f,
        "void main() {",
        fn + "\nvoid main() {",
    )
    flow = "    F = mix(F, round(target), flowTrust * .89 * whole);"
    f = once(
        f,
        flow,
        flow
        + """
    F = mix(F, target, moving * portion * (1. - smoothstep(.45, 1., distance(F, target))));""",
    )
    f = once(
        f,
        "smoothstep(.10, .43, f2)",
        "mix(smoothstep(.10, .43, f2), smoothstep(.018, .13, f2), portion)",
    )
    f = once(f, "mix(.745, 1., whole)", "mix(mix(.745, 1., whole), 1., portion)")
    # The second head uses the same 12 inputs. Fading by displacement
    # keeps the learned correction continuous across render sizes.
    call = f[
        f.index("        mediump vec4 m = movingGates(") : f.index(
            "        float alpha = clamp(.763"
        )
    ]
    # portion is frame-wide. Leave the second network and the five
    # additional history reads outside the integer-pan path.
    head = once(call, "m = movingGates(", "fm = fractionGates(")
    body = "".join("    " + line for line in (head + GAINS + CUBIC).splitlines(True))
    at = "        float sampleNow ="
    return once(f, at, "        if (portion > 0.) {\n" + body + "        }\n" + at)


def control(f, mode):
    # Only touch the accumulation fragment. Preserve flow, phase, the
    # unmodified motion network and all the same spatial replies.
    if mode == "prior_filter":
        return once(f, "d = mix(d, cubic, .94 * portion);", "")
    start = f.index("            mediump vec4 fm = fractionGates")
    if mode == "constant":
        end = f.index("            alpha = mix(alpha", start)
        return f[:start] + "            mediump vec4 fm = vec4(0.);\n" + f[end:]
    if mode == "original":
        return f[:start] + f[f.index("            // Five bilinear", start) :]
    raise ValueError("unknown Glide control")


def sources(record, *, check=True, mode=None):
    files = base.sources("balanced", json.loads(base.PINS.read_bytes()))
    files[base.PASS] = once(files[base.PASS], "phase[b], 8, 1", "phase[b], 9, 1")
    files[base.m.PHASE] = phase(files[base.m.PHASE])
    files[base.QUAD] = quad(files[base.QUAD])
    files[base.r.FRAGMENT] = fragment(files[base.r.FRAGMENT], base.m.params(record))
    if check and base.r.pins(files) != record["source"]:
        raise ValueError("changed fractional replay")
    if mode is not None:
        name = base.r.FRAGMENT
        files[name] = control(files[name], mode)
        if check and base.r.pins(files)[name] != record["controls"][mode]["fragment"]:
            raise ValueError("changed control fragment")
    return files


def stage(output, tools, *, mode=None):
    if output.exists() or output.is_symlink():
        raise FileExistsError(output)
    record = json.loads(RECORD.read_bytes())
    files = sources(record, mode=mode)
    expected = record if mode is None else record["controls"][mode]
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        t = Path(tmp) / "trial"
        base.stage("balanced", t, tools)
        hashes = base.compile_files("glide", t / "compositor", tools, files)
        if hashes != expected["shaders"]:
            raise ValueError("changed fractional shaders")
        output.mkdir()
        for f in t.iterdir():
            f.rename(output / f.name)
    return hashes


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("output", type=Path)
    p.add_argument("--tools", type=Path, required=True)
    p.add_argument("--control", choices=CONTROLS)
    args = p.parse_args()
    print(json.dumps(stage(args.output, args.tools, mode=args.control), sort_keys=True))
