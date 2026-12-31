"""Stage Reef from the Brake control without changing the default build."""

import argparse
import json
import tempfile
from pathlib import Path

import wake_results as control

wake = control.wake
flint = wake.flint
RECORD = Path(__file__).with_suffix(".json")


def profile():
    return json.loads(RECORD.read_bytes())


GUARD = """                    // When a putative three-phase slip is better explained by a
                    // short speed change, keep the phase and the earlier pace.
                    // Retain a strong existing fit, including during a burst.
                    if (ready && !releasing && prior == 0 && t == 3
                            && memory.z >= 3. && length(pace) > .34 && spread < 3.2) {
                        float fast = distance(actual, 3.*pace);
                        float slip = min(distance(actual,2.*pace+cur(1)),
                                         distance(actual,3.*pace+cur(2)));
                        if (bestLoss > .16 && fast < .30 && fast + .11 < slip) {
                            t = prior; older = false; chain = -4.; saved = pace / ratio;
                        }
                    }
"""
DETAIL = """        // Ease short transverse steps toward the nearest half sample.
        // For larger diagonals allow a small early anisotropic correction.
        // Fade both out on overshoot so Brake can shorten the track.
        float trustFit = smoothstep(.49,.55,min(speedFit.x,speedFit.y));
        float strength = gate * reach * (1.-smoothstep(1.33,1.45,max(speedFit.x,speedFit.y)));
        travel.xy *= 1. + strength * trustFit * (1.-age) * vec2(.014,-.026);
        vec2 correction = round(2.*travel.xy)*.5-travel.xy;
        travel.xy += .49*strength*(1.-trustFit)*correction*
                     (1. - smoothstep(vec2(.08),vec2(.17),abs(correction)));
"""


def compose():
    files = control.brake_sources()
    phase, quad = flint.base.m.PHASE, flint.base.QUAD
    start = wake.surf.PACE
    grid = "        float partGrid = length(travel.xy-round(travel.xy));"
    files[phase] = flint.once(files[phase], start, GUARD + start)
    files[quad] = flint.once(files[quad], grid, DETAIL + grid)
    return files


def sources(record):
    files = compose()
    if flint.base.r.pins(files) != record["source"]:
        raise ValueError("changed Reef replay")
    return files


def stage(output, tools):
    if output.exists() or output.is_symlink():
        raise FileExistsError(output)
    record = profile()
    files = sources(record)
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        trial = Path(tmp) / "trial"
        flint.beam.stage(trial, tools)
        hashes = flint.base.compile_files("reef", trial / "compositor", tools, files)
        if hashes != record["shaders"]:
            raise ValueError("changed Reef shaders")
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
