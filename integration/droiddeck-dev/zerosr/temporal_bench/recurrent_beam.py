"""Stage Beam on Arc with a compact display path and four phase hypotheses."""

import argparse
import json
import re
import tempfile
from pathlib import Path
from textwrap import indent

import recurrent_arc as arc

base = arc.base
once = arc.once
RECORD = Path(__file__).with_suffix(".json")

RETAIN = """            float stableFlow = band * portion * smoothstep(.24, .72, travel.w)
                              * smoothstep(.50, .82, abs(travel.x)) * smoothstep(.025, .10, range);
            alpha += .48 * stableFlow * (.92 - alpha);
            spatial += .34 * stableFlow;
            sharpen += .045 * stableFlow;
            cubic += .54 * stableFlow * (cubic - M);
"""

STATE = """    // Relative costs for each previous phase, and a velocity in source
    // pixels per arrival. A ledger revision invalidates both estimates.
    vec4 costs = vec4(.75), forecast = vec4(0.), path = vec4(.75), memory = vec4(0.);
    if (pc.cfg.w > .5 && pc.st.y < .5) {
        path = texelFetch(u_was, ivec2(9, 0), 0);
        memory = texelFetch(u_was, ivec2(10, 0), 0);
    }
"""

TRACK = """                float area = ratio.x * ratio.y;
                if (area > .40 && area < .50) {
                    vec2 actual = raw * ratio;
                    vec2 pace = memory.z > 1.5 ? memory.xy : step * ratio;
                    bool ready = memory.z > 1.5 && length(pace) > .16 && spread < 4.5;
                    float bestLoss = 100.;
                    int pick = prior;
                    // Only revisit a disputed phase. Never initiate a slip on a clean track.
                    if (ready && (following || prior != 0 || t != prior)) {
                        // Reconsider a close previous decision. Subtract both
                        // jitter errors before scoring a candidate transition.
                        for (int h = 0; h < 4; h++) {
                            float loss = 10.;
                            for (int j = 0; j < 4; j++) {
                                int s = (h - j) & 3;
                                vec2 delta = actual - (cur(h) - cur(prior)) + (old(j) - was.xy);
                                float e = distance(delta, float(s + 1) * pace);
                                // A doubled camera step can keep the same phase.
                                if (s == 0) e = min(e, distance(delta, 2. * pace) + (following ? .27 : .095));
                                e += s == 0 ? 0. : (following ? .04 : .085) + .02 * float(s);
                                if (releasing && s == int(track.y + .5)) e *= .44;
                                loss = min(loss, e + (j == prior ? 0. : .05 + path[j]));
                            }
                            costs[h] = loss;
                            if (loss < bestLoss) {
                                bestLoss = loss;
                                pick = h;
                            }
                        }
                        costs -= bestLoss;
                        if (pick != t && bestLoss < .52 && costs[t] > .085
                                && (following || (lastFlow.w > .85 && lastFlow.z < .55 && (t != prior || bestLoss < .28)))) {
                            t = pick; older = false;
                            chain = -5.; saved = pace / ratio;
                        }
                    }
                    // A paused stream can continue the queue or catch up.
                    // Compare both within the fine motion estimator's range.
                    if (releasing && track.y <= 3. && speed > .25 && spread < 4.) {
                        vec2 v = ready ? pace : step * ratio;
                        int jumpPhase = (prior + int(track.y)) & 3;
                        vec2 catchup = clamp(v * (1. + track.y) + cur(jumpPhase) - cur(prior), -4. * ratio, 4. * ratio);
                        float lag = distance(actual, v);
                        float catchCost = distance(actual, catchup);
                        if (abs(lag - catchCost) > .16 && min(lag, catchCost) < .58) {
                            t = lag < catchCost ? prior : jumpPhase;
                            older = false;
                            saved = v / ratio; chain = -5.;
                        }
                    }
                    // Learn pace on ordinary arrivals. Do not train on a jump.
                    if (following || chain < -.5 || t != prior) {
                        if (ready) forecast = vec4(pace, memory.z, 0.);
                    } else if (spread < 1.7 && length(actual) > .13 && length(actual) < 1.65) {
                        float n = distance(memory.xy, actual) < .49 ? min(memory.z, 4.) : 0.;
                        forecast = vec4(mix(memory.xy, actual, 1. / (n + 1.)), n + 1., 0.);
                    }
                }
"""


def phase(source):
    saved = "    vec2 saved = track.zw;"
    source = once(source, saved, STATE + saved)
    end = "            }\n            if (t != prior) { sum = vec4(-COOL);"
    source = once(source, end, TRACK + end)
    return once(
        source,
        "    o = at.x == 8 ?",
        """    costs[t] = 0.;
    if (onHold) forecast = memory;
    o = at.x == 10 ? forecast : at.x == 9 ? costs : at.x == 8 ?""",
    )


def fragment(source, weights):
    """Share Prism's eligibility branch to shorten live ranges across Arc."""
    source = once(source, arc.RETAIN, RETAIN)
    source = once(
        source,
        "    vec2 target = travel.xy;",
        """    float affinity = smoothstep(.40, .432, ratio) * (1. - smoothstep(.456, .50, ratio));
    affinity *= float(distance(move, pc.jit.xy) < .05);
    vec2 target = travel.xy;""",
    )
    source = once(
        source,
        "smoothstep(.45, 1., distance(F, target))",
        "smoothstep(.45 + .5 * affinity, 1. + 1.2 * affinity, distance(F, target))",
    )
    # Repeated arrivals carry exactly the same samples. The corrected
    # phase can imply apparent motion even when no pixels have moved.
    show = "#ifdef JSR_SHOW\n    if (pc.cfg.x <"
    source = once(source, show, "    if (travel.z < 0.) F = vec2(0.);\n" + show)
    # Local features and projections can use relaxed precision. Keep
    # coordinates and the history/writeback computation at full precision.
    head = once(arc.DISPLAY, "@PROJECTION@", arc.project(weights))
    folded = once(head, "band * usage * portion > 0. && range > 3. / 255.", "band > 0.")
    folded = re.sub(
        r"^        (vec4|float) ", r"        mediump \1 ", folded, flags=re.MULTILINE
    )
    # Apply colour compensation exactly once on either branch and before
    # the projection. Moving it past the projection changes the residual.
    # The inner branch already uses a scalar called amount.
    for token in ("vec2 amount =", "shown.yz += amount;", "dot(amount, vec2("):
        source = once(source, token, token.replace("amount", "tintAmount"))
    start = source.index("    }\n    // Compensate 60%")
    tint = source[start + 6 : source.index(head, start)]
    return once(
        source,
        "    }\n" + tint + head,
        indent(tint + folded, "    ")
        + "\n    } else {\n"
        + indent(tint, "    ")
        + "    }",
    )


def sources(record, *, check=True):
    parent = json.loads(arc.RECORD.read_bytes())
    files = arc.sources(parent)
    files[base.PASS] = once(files[base.PASS], "phase[b], 9, 1", "phase[b], 11, 1")
    files[base.m.PHASE] = phase(files[base.m.PHASE])
    # During cooldown use local flow. A negative travel.z value
    # marks a repeat while the fractional detail path is disabled.
    files[base.QUAD] = once(
        files[base.QUAD],
        "    portion = part;",
        """    float chain = texelFetch(u_phase, ivec2(8, 0), 0).y;
    if (abs(chain) > .5) travel.w = 0.;
    if (chain > .5) travel.z = -1.;
    portion = part;""",
    )
    files[base.r.FRAGMENT] = fragment(files[base.r.FRAGMENT], parent["weights"])
    if check and base.r.pins(files) != record["source"]:
        raise ValueError("changed Beam replay")
    return files


def stage(output, tools):
    if output.exists() or output.is_symlink():
        raise FileExistsError(output)
    record = json.loads(RECORD.read_bytes())
    files = sources(record)
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        trial = Path(tmp) / "trial"
        arc.stage(trial, tools)
        hashes = base.compile_files("beam", trial / "compositor", tools, files)
        if hashes != record["shaders"]:
            raise ValueError("changed Beam shaders")
        output.mkdir()
        for f in trial.iterdir():
            f.rename(output / f.name)
    return hashes


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("output", type=Path)
    p.add_argument("--tools", type=Path, required=True)
    args = p.parse_args()
    print(json.dumps(stage(args.output, args.tools), sort_keys=True))
