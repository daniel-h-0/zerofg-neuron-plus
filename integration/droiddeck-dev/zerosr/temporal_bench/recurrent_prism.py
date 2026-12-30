"""Stage Prism on Lift or isolate its cadence change on Focal reconstruction."""

import argparse
import json
import tempfile
from pathlib import Path

import numpy as np
import recurrent_lift as lift

base = lift.base
once = base.r.once
RECORD = Path(__file__).with_suffix(".json")

# A large raw displacement alone can be acceleration. Demand a tight
# fit to one skipped projection relative to both speed and steady error.
CATCH = """&& (cost + .20 * speed < .67
                            || (steady > .75 && cost < min(.46 * steady, .38 * speed) && length(raw) > 1.6 * speed
                                && spread < .28 && lastFlow.z < .40 && lastFlow.w > .9))"""
RETAIN = """            // Keep more aligned history on diagonal pans where both
            // components of the sampling grid change together.
            float diagonal = smoothstep(.12, .42, min(abs(travel.x), abs(travel.y)));
            float speed = length(travel.xy);
            float focus = smoothstep(.02, .22, abs(travel.x)) * (1. - smoothstep(.90, 1.29, speed)) * band * portion * smoothstep(.20, .75, travel.w)
                        * smoothstep(.045, .14, range) * mix(.08, 1., diagonal)
                        * smoothstep(.23, .61, speed)
                        * mix(.38, 1., smoothstep(.1, .4, abs(travel.x)));
            alpha += .95 * focus * (.94 - alpha);
            spatial += .20 * focus;
            sharpen += .14 * focus;
            cubic += .78 * focus * (cubic - M);
"""
# Keep display detail out of the recursive state. The four neighboring
# history reads include stored curvature as well as luma.
DISPLAY = """        float support = max(upDown, smoothstep(.02, .22, axis.x));
        float aligned = (1. - fast) * max(upDown, smoothstep(.08,.34,min(axis.x, axis.y)));
        float strong = smoothstep(.13,.39,range);
        strength *= support * mix(.12 + .60 * strong, 1.12, aligned);
        applied *= 1. - .14 * support * band * (1. - aligned);
        float beforeLift = shown.x;
        shown.x += applied + clamp(lift * strength, -7./255., 7./255.)
                 * band * usage * portion * clamp((range*255.-3.)/12.,0.,1.);
        mediump vec4 edge0 = val0;
        mediump vec4 edge1 = vec4(now.x-shown.x, M-shown.x, shown.x-beforeLift, shown.x-luma);
        mediump vec4 edge2 = vec4(ridge.xy, lobes.zw);
        vec2 sPhase = (fs-.5)*qs, hPhase = (fh-.5)*qh;
        mediump vec4 edge3 = vec4(sPhase*grad, hPhase*lobes.xy);
        vec2 west = textureLod(u_hist, uh - vec2(kh.x, 0.), 0.).xw;
        vec2 east = textureLod(u_hist, uh + vec2(kh.x, 0.), 0.).xw;
        vec2 north = textureLod(u_hist, uh - vec2(0., kh.y), 0.).xw;
        vec2 south = textureLod(u_hist, uh + vec2(0., kh.y), 0.).xw;
        vec2 hWide = M - .5 * vec2(west.x + east.x, north.x + south.x);
        vec2 hFine = (M4.w - .5 * vec2(west.y + east.y, north.y + south.y)) * SPAN;
        vec2 hSlope = .5 * vec2(east.x - west.x, south.x - north.x);
        vec2 hCurve = .5 * SPAN * vec2(east.y - west.y, south.y - north.y);
        mediump vec4 edge4 = vec4(hWide,hFine);
        mediump vec4 edge5 = vec4(dot(sPhase,hSlope),dot(hPhase,hCurve),dot(qs,hWide),dot(qh,hFine));
        mediump vec4 scale0 = cond0;
        mediump vec4 scale1 = vec4(qh.y*4.-.5,2.*travel.z-1.,min(1.5,range*4.)-.45,min(2.,f2)-.8);
        mediump vec4 scale2 = vec4(min(vec2(1.5),abs(vec2(4.*(now.x-M),2.*(lobes.z+lobes.w)))/(range+.025))-.5,cond2.zw);
        mediump vec4 scale3 = cond3;
        mediump float prism = @PROJECTION@;
        shown.x += band * usage * portion * clamp((range*255.-3.)/12.,0.,1.)
                 * support * clamp(prism * .96 + .022 * (hWide.x+hWide.y) * strong, -7./255., 7./255.);"""


def project(weights):
    """Factor a 24 by 16 bilinear form into five pairs of projections."""
    left, right = (np.asarray(weights[k], dtype=float) for k in ("left", "right"))
    if (
        left.shape != (24, 5)
        or right.shape != (5, 16)
        or not np.isfinite(left).all()
        or not np.isfinite(right).all()
    ):
        raise ValueError("invalid Prism factors")

    def expr(values, key):
        terms = []
        for start in range(0, len(values), 4):
            vec = ", ".join(f"{t:.8e}" for t in values[start : start + 4])
            terms.append(f"dot(vec4({vec}), {key}{start // 4})")
        return " + ".join(terms)

    return " +\n            ".join(
        f"({expr(l, 'edge')}) * ({expr(r, 'scale')})"
        for l, r in zip(left.T, right, strict=True)
    )


def fragment(source, weights):
    source = once(source, lift.RETAIN, RETAIN)
    tail = lift.DISPLAY[lift.DISPLAY.index("        shown.x += applied") :]
    return once(source, tail, once(DISPLAY, "@PROJECTION@", project(weights)))


def sources(record, *, check=True, phase_only=False):
    prior = json.loads(lift.RECORD.read_bytes())
    files = lift.sources(prior, phase_only=phase_only)
    phase = base.m.PHASE
    files[phase] = once(files[phase], "&& cost + .20 * speed < .67", CATCH)
    expected = record["source"]
    if phase_only:
        ref = json.loads(lift.focal.RECORD.read_bytes())
        expected = {**ref["source"], phase: expected[phase]}
    else:
        frag = base.r.FRAGMENT
        files[frag] = fragment(files[frag], record["weights"])
    if check and base.r.pins(files) != expected:
        raise ValueError("changed Prism replay")
    return files


def stage(output, tools, *, phase_only=False):
    if output.exists() or output.is_symlink():
        raise FileExistsError(output)
    record = json.loads(RECORD.read_bytes())
    files = sources(record, phase_only=phase_only)
    expected = record["shaders"]
    if phase_only:
        prior = json.loads(lift.focal.RECORD.read_bytes())
        expected = {**prior["shaders"], "phase": expected["phase"]}
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        t = Path(tmp) / "trial"
        lift.stage(t, tools, phase_only=phase_only)
        hashes = base.compile_files("prism", t / "compositor", tools, files)
        if hashes != expected:
            raise ValueError("changed Prism shaders")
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
