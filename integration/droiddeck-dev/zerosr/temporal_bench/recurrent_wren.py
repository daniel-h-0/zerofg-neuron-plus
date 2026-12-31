"""Stage Wren as a separate replay. Preserve Finch's history and worker interfaces."""

import argparse
import json
import tempfile
from pathlib import Path

import finch_direction
import recurrent_finch as finch

flint = finch.flint
RECORD = Path(__file__).with_suffix(".json")


def profile():
    return json.loads(RECORD.read_bytes())


BEFORE = """                    // If a third loss returns to the previous sampling position,
                    // compare it even when the current vote chose two skips.
                    if (!following && prior == 0 && (t == 2 || (t == 0 && chain < -.5)) &&
                            memory.z >= 2. && length(pace) > .43 && spread < 4.5 &&
                            distance(actual,4.*pace) < .92 && distance(actual,3.*pace) > .32 &&
                            length(actual) > 3.2*length(pace)) {
                        vec2 origin = seen - pc.jit.xy;
                        float sameGrid = matchCost(4.*pace);
                        float ordinary = matchCost(origin+4.*pace);
                        float two = matchCost(origin+cur(2)+3.*pace);
                        float lateral = abs(dot(actual,vec2(-pace.y,pace.x))) / length(pace);
                        if (sameGrid < .95*ordinary && sameGrid < .96*two &&
                                sameGrid < 1.04*matchCost(origin+3.*pace) && lateral > .16) {
                            t = 3; older = false; chain = -5.; saved = pace/ratio;
                        } else if (t == 2 && ordinary < .88*sameGrid && ordinary < .94*two && lateral < .25) {
                            t = 0; older = false; chain = -4.; saved = pace/ratio;
                        }
                    }
"""
AFTER = """                    // A transverse projection can hide most of an extra step.
                    if (ready && recent && lead == 1 && costs[1] < .13 && prior == 0 && t == 0 && memory.z >= 3.
                            && spread < .6 && length(pace) > .40 &&
                            dot(cur(1),pace) < -.55*dot(pace,pace)) {
                        vec2 slip = 2.*pace+cur(1);
                        float error = distance(actual,slip);
                        float kept = distance(actual,pace);
                        if (error < .36 && kept > .25 && error < 1.3*kept && distance(actual,2.*pace) > .33) {
                            vec2 origin = seen - pc.jit.xy;
                            float vote = matchCost(origin+slip);
                            if (vote < .94*matchCost(origin+pace) && vote < matchCost(origin+2.*pace)) {
                                t = 1; older = false; chain = -5.; saved = pace/ratio;
                            }
                        }
                    }
                    // With only one motion sample, defer a slip when a
                    // straight acceleration explains both components.
                    if (!following && prior == 0 && t == 1 && memory.z == 1. && spread < .14
                            && length(pace) > .32 && distance(actual,3.*pace) < .18 &&
                            distance(actual,3.*pace) < distance(actual,2.*pace+cur(1))) {
                        t = 0; older = false; chain = -4.; saved = pace/ratio;
                    }
"""


def compose(record):
    files = finch_direction.sources()
    phase, frag = flint.base.m.PHASE, flint.base.r.FRAGMENT
    for anchor, insertion in (
        ("                    // After three missing pictures", BEFORE),
        ("                    // Learn pace on ordinary arrivals.", AFTER),
    ):
        files[phase] = flint.once(files[phase], anchor, insertion + anchor)
    # The fitted projection includes its scale. The display clamp is unchanged.
    files[frag] = flint.once(
        files[frag],
        finch.project(finch.profile()["weights"]),
        finch.project(record["weights"]),
    )
    files[frag] = flint.once(files[frag], "0.47 * detail,", "1. * detail,")
    return files


def sources(record):
    files = compose(record)
    if flint.base.r.pins(files) != record["source"]:
        raise ValueError("changed Wren replay")
    return files


def stage(output, tools):
    record = profile()
    return stage_trial(output, tools, "wren", record, sources(record))


def stage_trial(output, tools, name, record, files):
    if output.exists() or output.is_symlink():
        raise FileExistsError(output)
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        trial = Path(tmp) / "trial"
        flint.beam.stage(trial, tools)
        hashes = flint.base.compile_files(name, trial / "compositor", tools, files)
        if hashes != record["shaders"]:
            raise ValueError("changed Wren shaders")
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
