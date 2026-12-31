"""Stage Swell over Tide, leaving the normal build untouched."""

import argparse
import json
import tempfile
from pathlib import Path

import recurrent_tide as tide

flint = tide.flint
RECORD = Path(__file__).with_suffix(".json")

GAPS = """                    // A two-picture loss advances three camera steps and
                    // shifts jitter twice. Also test triple speed without a loss,
                    // since it has exactly the same camera displacement.
                    if (ready && !following && memory.z >= 3. && t == prior && spread < 1.) {
                        vec2 jump = actual - (cur((prior+2)&3)-cur(prior));
                        float missed = length(jump - 3.*pace);
                        float kept = min(distance(actual, pace),distance(actual, 2.*pace));
                        float single = length(actual - (cur((prior+1)&3)-cur(prior)) - 2.*pace);
                        if (missed < .38 && kept > .35 && missed < .88 * kept
                                && missed < .55 * single && missed < distance(actual, 3.*pace)) {
                            t = (prior+2)&3; older = false; chain = -5.; saved = pace / ratio;
                        }
                    }
"""

# Restore fractional support from the corrected position. Raise
# detail confidence with displacement disagreement inside the gate.
SAMPLE = """    if (pc.cfg.w > .5 && chain == 0. && distance(move,pc.jit.xy) < .05) {
        vec2 avg = texelFetch(u_phase,ivec2(8,0),0).zw;
        float rough = texelFetch(u_phase,ivec2(10,0),0).w;
        float ratio = (pc.size.x / pc.size.z) * (pc.size.y / pc.size.w);
        float band = smoothstep(.40,.432,ratio) * (1. - smoothstep(.456,.50,ratio));
        float spacing = min(pc.size.x / 128., pc.size.y / 80.);
        float diag = smoothstep(.20,.35,min(abs(avg.x),abs(avg.y)));
        float amt = smoothstep(.25,.42,rough) * diag * smoothstep(.90,1.19,max(abs(avg.x),abs(avg.y)))
                  * (1. - smoothstep(1.1,1.52,distance(avg,v.xy)));
        float gate = sqrt(sqrt(amt)) * band * same * smoothstep(6.,8.,spacing);
        travel.xy = mix(travel.xy, avg, gate);
        float partGrid = length(travel.xy-round(travel.xy));
        float fraction = smoothstep(.10,.21,partGrid);
        portion = max(portion, gate * fraction);
        float confidence = .13 + .77 * smoothstep(.32,.58,distance(avg,v.xy));
        travel.z = mix(travel.z, max(.65,travel.z), confidence * gate);
    }
"""


def profile():
    return json.loads(RECORD.read_bytes())


def compose():
    files = tide.sources(tide.profile())
    phase, quad = flint.base.m.PHASE, flint.base.QUAD
    marker = "                    // Learn pace on ordinary arrivals."
    files[phase] = flint.once(files[phase], marker, GAPS + marker)
    files[quad] = flint.once(files[quad], tide.SAMPLE, SAMPLE)
    return files


def sources(record):
    files = compose()
    if flint.base.r.pins(files) != record["source"]:
        raise ValueError("changed Swell replay")
    return files


def stage(output, tools):
    if output.exists() or output.is_symlink():
        raise FileExistsError(output)
    record = profile()
    files = sources(record)
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        trial = Path(tmp) / "trial"
        flint.beam.stage(trial, tools)
        hashes = flint.base.compile_files("swell", trial / "compositor", tools, files)
        if hashes != record["shaders"]:
            raise ValueError("changed Swell shaders")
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
