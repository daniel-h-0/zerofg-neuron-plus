"""Stage Tide over Coast Recovery, leaving the normal build untouched."""

import argparse
import json
import tempfile
from pathlib import Path

import recurrent_coast as coast

flint = coast.flint
RECORD = Path(__file__).with_suffix(".json")

# Measure both alternatives in input pixels. Keep the release branch independent.
GAPS = """                    // A missed picture advances both the scene and the jitter.
                    // A faster camera can explain the former but not the latter.
                    if (!following && ready && t == prior && memory.z >= 2.) {
                        vec2 delta = actual - (cur((prior+1)&3) - cur(prior));
                        float missed = length(delta - 2.*pace);
                        float kept = min(distance(actual, pace), distance(actual, 2.*pace));
                        if (missed < .24 && kept > .50 && missed < .34 * kept && length(actual) > .4) {
                            t = (prior+1)&3; older = false; chain = -5.; saved = pace / ratio;
                        }
                    }
                    // After a gap the whole path can be expensive. Require a
                    // wider margin before accepting the cheaper alternative.
                    // Require another observation for a reversal of the predicted pace.
                    if (ready && recent && bestLoss < .82 && costs[t] > .43 && spread < 1.6
                            && (dot(actual,pace) > 0. || memory.z >= 3.)) {
                        t = pick; older = false; chain = -5.; saved = pace / ratio;
                    }
"""

# Texel 8.zw holds recovery velocity during a hold or gap. Only reuse
# those channels on ordinary frames. Do not feed the estimate into votes.
ESTIMATE = """    if (at.x == 10 && chain == 0. && track.y == 0. && valid >= 8. && pc.st.y < .5 && t == prior) {
        vec2 instant = driftSum / max(valid,1.);
        float discrepancy = distance(lastFlow.xy,instant);
        float jitter = smoothstep(.32,.60,discrepancy) * (1. - smoothstep(.94,1.55,discrepancy));
        forecast.w = max(.86 * memory.w, jitter * smoothstep(.64,.86,length(lastFlow.xy)));
    }
    if (at.x == 8 && chain == 0.) {
        vec2 instant = driftSum / max(valid,1.);
        float agree = smoothstep(.66,.94,coherence) * (1. - smoothstep(.60,1.7,spread));
        float aligned = dot(track.zw,instant) / max(length(track.zw) * length(instant),.01);
        float weight = smoothstep(.30,.81,aligned) * (1. - smoothstep(.82,1.55,distance(instant,track.zw)));
        saved = mix(instant,track.zw,.75 * weight * float(track.y == 0.) * agree);
        if (pc.st.y >= .5 || t != prior || valid < 8. || agree < .23) saved = vec2(0.);
    }
"""

# Smooth the displacement used for sampling, never sharpen the displayed image.
SAMPLE = """    if (pc.cfg.w > .5 && chain == 0. && distance(move,pc.jit.xy) < .05) {
        vec2 avg = texelFetch(u_phase,ivec2(8,0),0).zw;
        float rough = texelFetch(u_phase,ivec2(10,0),0).w;
        float ratio = (pc.size.x / pc.size.z) * (pc.size.y / pc.size.w);
        float band = smoothstep(.40,.432,ratio) * (1. - smoothstep(.456,.50,ratio));
        float spacing = min(pc.size.x / 128., pc.size.y / 80.);
        float diag = smoothstep(.23,.47,min(abs(avg.x),abs(avg.y)));
        float amt = smoothstep(.25,.79,rough) * diag * smoothstep(.90,1.19,max(abs(avg.x),abs(avg.y)))
                  * (1. - smoothstep(1.1,1.52,distance(avg,v.xy)));
        travel.xy = mix(travel.xy,avg,amt * band * same * smoothstep(6.,8.,spacing));
    }
"""


def profile():
    return json.loads(RECORD.read_bytes())


def sources(record):
    files = coast.sources(coast.profile(True), recovery_only=True)
    phase, quad = flint.base.m.PHASE, flint.base.QUAD
    for key, marker, text in (
        (phase, "                    // Learn pace on ordinary arrivals.", GAPS),
        (phase, "    if (onHold) forecast = memory;", ESTIMATE),
        (quad, "    src = uv * pc.size.xy - .5;", SAMPLE),
    ):
        files[key] = flint.once(files[key], marker, text + marker)
    if flint.base.r.pins(files) != record["source"]:
        raise ValueError("changed Tide replay")
    return files


def stage(output, tools):
    if output.exists() or output.is_symlink():
        raise FileExistsError(output)
    record = profile()
    files = sources(record)
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        trial = Path(tmp) / "trial"
        flint.beam.stage(trial, tools)
        hashes = flint.base.compile_files("tide", trial / "compositor", tools, files)
        if hashes != record["shaders"]:
            raise ValueError("changed Tide shaders")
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
