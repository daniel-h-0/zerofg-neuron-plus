"""Build the Lift replay on Focal without changing the live compositor."""

import argparse
import json
import tempfile
from pathlib import Path

import numpy as np
import recurrent_focal as focal

base = focal.base
once = base.r.once
RECORD = Path(__file__).with_suffix(".json")

# A single skipped projection should explain a coherent fast pan more
# precisely than a slow one. At low residuals allow a small noise floor.
ONE = """&& cost < min(.51, .78 * steady) && lead == 1
                        && cost + .20 * speed < .67
                        && (steady > .40 * speed || cost < max(.15, .55 * steady))"""
# Reject the two-skip interpretation if an older picture already
# supports a single slip. Reuse Crest's bounded follow-up interval.
TWO = """                if (!following && prior == 0 && lead == 2 && lastFlow.w > .82 && lastFlow.z < .48
                        && speed > .45 && steady > .74 && spread < 2.7 && own < .085 * all
                        && cost < min(.56, .49 * steady) && length(raw) > 1.1
                        && ago[1] < .13 * all) {
                    t = lead; older = false;
                    chain = -5.; saved = mix(step,picked,.18);
                }
"""
RETAIN = """            // Keep more aligned history on diagonal pans where both
            // components of the sampling grid change together.
            float diagonal = smoothstep(.12, .42, min(abs(travel.x), abs(travel.y)));
            float speed = length(travel.xy);
            float focus = band * portion * smoothstep(.20, .75, travel.w)
                        * smoothstep(.045, .14, range) * mix(.34, 1., diagonal)
                        * smoothstep(.23, .61, speed)
                        * mix(.38, 1., smoothstep(.1, .4, abs(travel.x)));
            alpha += .69 * focus * (.94 - alpha);
            spatial += .14 * focus;
            sharpen += .07 * focus;
            cubic += .43 * focus * (cubic - M);
"""
DISPLAY = """        mediump vec4 sense0 = val0;
        mediump vec4 sense1 = vec4(val1.xy, applied, curve);
        mediump vec4 sense2 = vec4(ridge);
        mediump vec4 sense3 = vec4(lobes.zw, val3.xy);
        mediump vec4 sense4 = vec4((fs-.5)*qs*grad, (fh-.5)*qh*lobes.xy);
        mediump vec4 cond0 = vec4(1.,qs*4.-.66,qh.x*4.-.5);
        mediump vec4 cond1 = vec4(qh.y*4.-.5,2.*travel.z-1.,min(2.,range*3.)-.5,min(2.,f2)-.8);
        mediump vec4 cond2 = vec4(portion-.7,travel.w-.75,min(vec2(1.5),abs(grad)*normed));
        mediump vec4 cond3 = vec4(min(vec2(1.75),abs(travel.xy))-vec2(.6,.4),(fs-.5)*(fh-.5)*4.);
        mediump float lift = @PROJECTION@;
        // Temper the lift at high speed, especially on diagonals.
        float diagonal = smoothstep(.12, .42, min(abs(travel.x), abs(travel.y)));
        float fast = smoothstep(.87, 1.34, length(travel.xy));
        float strength = .77 - fast * mix(.12, .36, diagonal);
        shown.x += applied + clamp(lift * strength, -7./255., 7./255.)
                 * band * usage * portion * clamp((range*255.-3.)/12.,0.,1.);"""


def project(weights):
    """Factor a 20 by 16 bilinear form into five pairs of projections."""
    left, right = (np.asarray(weights[k], dtype=float) for k in ("left", "right"))
    if (
        left.shape != (20, 5)
        or right.shape != (5, 16)
        or not np.isfinite(left).all()
        or not np.isfinite(right).all()
    ):
        raise ValueError("invalid Lift factors")

    def expr(values, key):
        terms = []
        for start in range(0, len(values), 4):
            vec = ", ".join(f"{t:.8e}" for t in values[start : start + 4])
            terms.append(f"dot(vec4({vec}), {key}{start // 4})")
        return " + ".join(terms)

    return " +\n            ".join(
        f"({expr(l, 'sense')}) * ({expr(r, 'cond')})"
        for l, r in zip(left.T, right, strict=True)
    )


def phase(source):
    source = once(source, "&& cost < min(.51, .78 * steady) && lead == 1", ONE)
    anchor = "                if (believable && newer"
    return once(source, anchor, TWO + anchor)


def fragment(source, weights):
    anchor = "    vec4 ridge = vec4(0.), lobes = vec4(0.);"
    source = once(
        source,
        anchor,
        anchor
        + "\n    float band = smoothstep(.40,.432,area) * (1. - smoothstep(.456,.50,area));",
    )
    anchor = "            d = mix(d, cubic, .94 * portion);"
    source = once(source, anchor, RETAIN + anchor)
    anchor = "        shown.x += clamp(delta,-11./255.,11./255.) * usage * portion * clamp((range*255.-3.)/12.,0.,1.);"
    applied = anchor.replace("shown.x +=", "float applied =")
    return once(
        source, anchor, applied + "\n" + once(DISPLAY, "@PROJECTION@", project(weights))
    )


def sources(record, *, check=True, phase_only=False):
    prior = json.loads(focal.RECORD.read_bytes())
    files = focal.sources(prior)
    files[base.m.PHASE] = phase(files[base.m.PHASE])
    expected = record["source"]
    if phase_only:
        expected = {**prior["source"], base.m.PHASE: expected[base.m.PHASE]}
    else:
        files[base.r.FRAGMENT] = fragment(files[base.r.FRAGMENT], record["weights"])
    if check and base.r.pins(files) != expected:
        raise ValueError("changed Lift replay")
    return files


def stage(output, tools, *, phase_only=False):
    if output.exists() or output.is_symlink():
        raise FileExistsError(output)
    record = json.loads(RECORD.read_bytes())
    files = sources(record, phase_only=phase_only)
    expected = record["shaders"]
    if phase_only:
        prior = json.loads(focal.RECORD.read_bytes())
        expected = {**prior["shaders"], "phase": expected["phase"]}
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        t = Path(tmp) / "trial"
        focal.stage(t, tools)
        hashes = base.compile_files("lift", t / "compositor", tools, files)
        if hashes != expected:
            raise ValueError("changed Lift shaders")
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
