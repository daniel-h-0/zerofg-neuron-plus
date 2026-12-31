"""Stage Wake over Surf, leaving the normal build untouched."""

import argparse
import json
import tempfile
from pathlib import Path

import recurrent_surf as surf

flint = surf.flint
RECORD = Path(__file__).with_suffix(".json")


def profile():
    return json.loads(RECORD.read_bytes())


RECOVERY = """                                // When tiles disagree, require a closer fit to
                                // triple speed. A broad flow distribution can
                                // hide the extra jitter of a real skip.
                                if (s == 0 && j == prior && recent && prior == 0) {
                                    float fast = distance(delta,3.*pace);
                                    if (spread < .60 || (spread < 2.6 && fast < .52))
                                        e = min(e, fast + .19);
                                }
"""
ONSET = """                    // Compare candidate speeds at the original projection
                    // with one or two lost projections. A clear margin
                    // between hypotheses permits a decision on arrival.
                    if (ready && !following && prior == 0 && spread < 2.
                            && length(pace) > .29 && lastFlow.w > .90 && lastFlow.z < .55) {
                        float normal = distance(actual,pace);
                        float surge = min(distance(actual,2.*pace),distance(actual,3.*pace));
                        float one = distance(actual,2.*pace + cur(1));
                        float two = distance(actual,3.*pace + cur(2));
                        float lost = min(one,two);
                        if (t != prior && surge + .23 < lost && surge < .48 && normal > .40) {
                            t = prior; older = false; chain = -4.; saved = pace / ratio;
                        } else if ((t == 0 || t == 3) && normal > .42 && lost < .51
                                   && lost + .18 < min(normal,surge) && abs(one-two) > .13) {
                            t = one < two ? 1 : 2; older = false; chain = -5.; saved = pace / ratio;
                        }
                    }
"""
DETAIL = """        vec4 fit = texelFetch(u_phase,ivec2(10,0),0);
        vec2 pace = fit.xy * (pc.size.zw / pc.size.xy);
        float age = smoothstep(1.,4.,fit.z);
        vec2 speedFit = abs(avg);
        float reach = smoothstep(1.11,1.23,max(speedFit.x,speedFit.y));
        float across = smoothstep(.55,.60,min(speedFit.x,speedFit.y));
        float lock = reach * age * (1.-smoothstep(.20,.45,distance(avg,pace)));
        avg = mix(avg, pace, .74 * across * lock * smoothstep(.06,.19,distance(avg,pace)));
        travel.xy = mix(travel.xy, avg, gate);
        travel.xy *= 1. + gate * reach * mix(vec2(.022),vec2(.015 * across), age);
"""


def compose():
    files = surf.sources(surf.profile())
    phase, quad = flint.base.m.PHASE, flint.base.QUAD
    files[phase] = flint.once(files[phase], surf.FAST, RECOVERY)
    files[phase] = flint.once(files[phase], surf.PACE, ONSET + surf.PACE)
    # Blend toward the fitted velocity as the track matures and
    # compensate for the shorter estimate while it settles.
    files[quad] = flint.once(
        files[quad],
        "        travel.xy = mix(travel.xy, avg, gate);",
        "\n" + DETAIL.rstrip(),
    )
    return files


def sources(record):
    files = compose()
    if flint.base.r.pins(files) != record["source"]:
        raise ValueError("changed Wake replay")
    return files


def stage(output, tools):
    if output.exists() or output.is_symlink():
        raise FileExistsError(output)
    record = profile()
    files = sources(record)
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        trial = Path(tmp) / "trial"
        flint.beam.stage(trial, tools)
        hashes = flint.base.compile_files("wake", trial / "compositor", tools, files)
        if hashes != record["shaders"]:
            raise ValueError("changed Wake shaders")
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
