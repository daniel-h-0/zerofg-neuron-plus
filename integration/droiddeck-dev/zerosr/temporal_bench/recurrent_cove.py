"""Stage Cove from the Reef control without changing the default build."""

import argparse
import json
import tempfile
from pathlib import Path

import recurrent_reef as reef

flint = reef.flint
RECORD = Path(__file__).with_suffix(".json")


def profile():
    return json.loads(RECORD.read_bytes())


GUARD = """                    // After three missing pictures the jitter returns to
                    // the previous projection. Compare the luma pair at that
                    // displacement with a faster camera on a normal clock.
                    if (!following && prior == 0 && t == 0 && chain == 0.
                            && memory.z >= 2. && length(pace) > .43
                            && (memory.z >= 3. || spread < 3.)
                            && distance(actual, 4.*pace) < (memory.z >= 3. ? .90 : .70)
                            && distance(actual, 3.*pace) > .34
                            && length(actual) > 3.2*length(pace)) {
                        vec2 offset = seen - pc.jit.xy;
                        float lap = matchCost(4.*pace);
                        float fast = matchCost(offset+4.*pace);
                        if (lap < .99*fast && lap < .98*matchCost(offset+cur(2)+3.*pace)
                                && lap < .98*matchCost(offset+cur(1)+2.*pace)) {
                            float triple = matchCost(offset+3.*pace);
                            if (lap < .94*triple || (lap < .97*fast && lap < 1.04*triple)) {
                                t = 3; older = false; chain = -5.; saved = pace/ratio;
                            }
                        }
                    }
"""
DETAIL = """        // Ease short transverse steps toward the nearest half sample.
        // For larger diagonals allow a small early anisotropic correction.
        // Fade both out on overshoot so Brake can shorten the track.
        float trustFit = smoothstep(.49,.55,min(speedFit.x,speedFit.y));
        float early = reach*smoothstep(1.12,1.16,max(speedFit.x,speedFit.y));
        float mature = smoothstep(1.20,1.23,max(speedFit.x,speedFit.y));
        float strength = gate * mix(early,mature,smoothstep(2.,4.,fit.z))
                       * (1.-smoothstep(1.33,1.45,max(speedFit.x,speedFit.y)));
        travel.xy *= 1. + strength * trustFit * (1.-age) * vec2(.045,-.065);
        vec2 correction = round(2.*travel.xy)*.5-travel.xy;
        travel.xy += .75*strength*(1.-trustFit)*correction*
                     (1. - smoothstep(vec2(.08),vec2(.17),abs(correction)));
"""
WEIGHT = """        // Let a mature, shallow diagonal keep more of the
        // current projection when history approaches a half sample.
        confidence -= .15 * strength * age * (1.-smoothstep(.44,.52,min(speedFit.x,speedFit.y)));
"""


def compose():
    files = reef.sources(reef.profile())
    phase, quad = flint.base.m.PHASE, flint.base.QUAD
    start = reef.wake.surf.PACE
    weight = "        travel.z = mix(travel.z, max(.65,travel.z), confidence * gate);"
    files[phase] = flint.once(files[phase], start, GUARD + start)
    files[quad] = flint.once(files[quad], reef.DETAIL, DETAIL)
    files[quad] = flint.once(files[quad], weight, WEIGHT + weight)
    return files


def sources(record):
    files = compose()
    if flint.base.r.pins(files) != record["source"]:
        raise ValueError("changed Cove replay")
    return files


def stage(output, tools):
    if output.exists() or output.is_symlink():
        raise FileExistsError(output)
    record = profile()
    files = sources(record)
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        trial = Path(tmp) / "trial"
        flint.beam.stage(trial, tools)
        hashes = flint.base.compile_files("cove", trial / "compositor", tools, files)
        if hashes != record["shaders"]:
            raise ValueError("changed Cove shaders")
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
