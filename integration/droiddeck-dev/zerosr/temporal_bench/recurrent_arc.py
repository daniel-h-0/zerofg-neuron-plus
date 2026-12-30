"""Stage Arc on Prism or isolate its cadence change on Focal reconstruction."""

import argparse
import json
import tempfile
from pathlib import Path

import numpy as np
import recurrent_prism as prism

base = prism.base
once = base.r.once
RECORD = Path(__file__).with_suffix(".json")

# A repeated camera step can occur with or without a missing jitter phase.
# Test both hypotheses before arming the multi-frame recovery logic.
ADJUST = """                // Compare an extra step of camera motion at the submitted
                // phase with advancing the projection sequence as well.
                if (!following && prior == 0 && speed > .42 && lastFlow.w > .90
                        && lastFlow.z < .40 && spread < 1.25) {
                    vec2 twice = (raw - 2. * step) * ratio;
                    float surge = length(twice);
                    vec2 slip = cur(1) - cur(0);
                    float one = length(twice - slip);
                    bool closePair = lead == 2 && one < .26 && one < 1.25 * cost;
                    bool singleGap = lead == 1 && one < .11 && own < .28 * all;
                    if (t != prior && speed > .85 && surge < min(.40, cost - .055)
                            && steady > .70) {
                        t = prior; older = false;
                        chain = -2.; saved = step;
                    } else if (t != 1 && (closePair || singleGap) && surge > .42 && steady > .55 && spread < .36) {
                        t = 1; older = false;
                        chain = -5.; saved = mix(step, .5 * (raw - slip / ratio), .25);
                    }
                }
"""
# Retain more registered history at reliable horizontal velocities. Vertical
# pans keep Prism's update rate. The display projection never enters history.
RETAIN = """            float stableFlow = band * portion * smoothstep(.24, .72, travel.w)
                              * smoothstep(.50,.82,abs(travel.x)) * smoothstep(.025,.10,range);
            alpha += .36 * stableFlow * (.92 - alpha);
            spatial += .065 * stableFlow;
            sharpen += .025 * stableFlow;
            cubic += .18 * stableFlow * (cubic - M);
"""
# Sample only already-bound views. Tight and linear luma disagree near
# edges. Taper inconsistent samples before estimating missing contrast.
DISPLAY = """    if (pc.cfg.w > .5 && band * usage * portion > 0. && range > 3. / 255. && distance(move, pc.jit.xy) < .05) {
        vec2 arcFlow = F * pc.size.xy / pc.size.zw;
        vec2 a0 = src + move;
        vec2 a1 = src + arcFlow + pc.er[0].xy;
        vec2 a2 = src + 2. * arcFlow + pc.er[1].xy;
        vec2 a3 = src + 3. * arcFlow + pc.er[2].xy;
        vec3 yc = vec3(.25,.50,.25);
        vec4 v0 = placed(u_cur,a0,kc,.28);
        vec4 v1 = placed(prior1,a1,kc,.28);
        vec4 v2 = placed(prior2,a2,kc,.28);
        vec4 v3 = placed(prior3,a3,kc,.28);
        vec4 loose = vec4(now.x, dot(textureLod(prior1,(a1+.5)*kc,0.).rgb,yc),
                          dot(textureLod(prior2,(a2+.5)*kc,0.).rgb,yc),dot(textureLod(prior3,(a3+.5)*kc,0.).rgb,yc));
        vec4 tight = vec4(dot(v0.rgb,yc),dot(v1.rgb,yc),dot(v2.rgb,yc),dot(v3.rgb,yc));
        vec4 vote = vec4(v0.w,v1.w,v2.w,v3.w);
        vec4 place = vote / dot(vote,vec4(1.));
        vec4 resid = loose - shown.x;
        vec4 boost = tight - loose;
        vec4 limit = vec4(.024 + .60 * range);
        vec4 valid = 1. - smoothstep(.35 * limit,limit,abs(resid));
        vec4 clean = valid * resid;
        vec4 extra = valid * boost;
        vec4 tap0 = clean;
        vec4 tap1 = extra;
        vec4 tap2 = vec4(dot(place,clean),dot(place,extra),dot(place*vote,clean),dot(place*vote,extra));
        vec4 tap3 = vec4(res,bend,was,lap);
        vec4 tap4 = vec4(ridge.xy,M-shown.x,luma-shown.x);
        vec4 tap5 = vec4(dot(qs,lobes.zw),ridge.z,dot(place*place,clean),dot(place*place,extra));
        vec4 state0 = vec4(1.,4.*qs-.5,2.*travel.z-1.);
        vec4 state1 = vec4(qh*4.-.5, 2.*dot(valid, vec4(.25))-1.,min(1.4,range*4.)-.5);
        vec4 state2 = vec4(min(abs(travel.xy),vec2(1.75))-vec2(.6,.4),dot(vote,vec4(.75))-.5,min(2.,4.*abs(dot(place,clean))/(range+.025))-.5);
        float arcGate = band * usage * portion * clamp((range*255.-3.)/12.,0.,1.);
        float correction = @PROJECTION@;
        shown.x += arcGate * clamp(.94 * correction, -11./255., 11./255.);
    }"""


def project(weights):
    """Factor a 24 by 12 bilinear form into four pairs of projections."""
    left, right = (np.asarray(weights[k], dtype=float) for k in ("left", "right"))
    if (
        left.shape != (24, 4)
        or right.shape != (4, 12)
        or not np.isfinite(left).all()
        or not np.isfinite(right).all()
    ):
        raise ValueError("invalid Arc factors")

    def expr(values, key):
        terms = []
        for start in range(0, len(values), 4):
            vec = ", ".join(f"{t:.8e}" for t in values[start : start + 4])
            terms.append(f"dot(vec4({vec}), {key}{start // 4})")
        return " + ".join(terms)

    return " +\n            ".join(
        f"({expr(l, 'tap')}) * ({expr(r, 'state')})"
        for l, r in zip(left.T, right, strict=True)
    )


def fragment(source, weights):
    recur = "            d = mix(d, cubic, .94 * portion);"
    source = once(source, recur, RETAIN + recur)
    after = "    shown.x -= .60 * dot(amount, vec2(.1404, .4304));"
    return once(
        source, after, after + "\n" + once(DISPLAY, "@PROJECTION@", project(weights))
    )


def sources(record, *, check=True, phase_only=False):
    prior = json.loads(prism.RECORD.read_bytes())
    files = prism.sources(prior, phase_only=phase_only)
    phase = base.m.PHASE
    end = "            }\n            if (t != prior) { sum = vec4(-COOL);"
    files[phase] = once(files[phase], end, ADJUST + end)
    expected = record["source"]
    if phase_only:
        ref = json.loads(prism.lift.focal.RECORD.read_bytes())
        expected = {**ref["source"], phase: expected[phase]}
    else:
        frag = base.r.FRAGMENT
        files[frag] = fragment(files[frag], record["weights"])
    if check and base.r.pins(files) != expected:
        raise ValueError("changed Arc replay")
    return files


def stage(output, tools, *, phase_only=False):
    if output.exists() or output.is_symlink():
        raise FileExistsError(output)
    record = json.loads(RECORD.read_bytes())
    files = sources(record, phase_only=phase_only)
    expected = record["shaders"]
    if phase_only:
        prior = json.loads(prism.lift.focal.RECORD.read_bytes())
        expected = {**prior["shaders"], "phase": expected["phase"]}
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        t = Path(tmp) / "trial"
        prism.stage(t, tools, phase_only=phase_only)
        hashes = base.compile_files("arc", t / "compositor", tools, files)
        if hashes != expected:
            raise ValueError("changed Arc shaders")
        output.mkdir()
        for f in t.iterdir():
            f.rename(output / f.name)
    return hashes


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("output", type=Path)
    p.add_argument("--tools", type=Path, required=True)
    p.add_argument(
        "--phase-only", action="store_true", help="keep Focal reconstruction"
    )
    args = p.parse_args()
    print(
        json.dumps(
            stage(args.output, args.tools, phase_only=args.phase_only), sort_keys=True
        )
    )
