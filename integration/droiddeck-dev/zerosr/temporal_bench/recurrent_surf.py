"""Stage Surf over Swell, leaving the normal build untouched."""

import argparse
import json
import tempfile
from pathlib import Path

import recurrent_swell as swell

flint = swell.flint
RECORD = Path(__file__).with_suffix(".json")


def profile():
    return json.loads(RECORD.read_bytes())


# Keep the additional speed hypothesis local to the current projection
# during recovery. A different preceding phase cannot use this discount.
FAST = """                                // Re-evaluate a fast arrival without rewriting
                                // an earlier decision or assuming a release.
                                if (s == 0 && j == prior && recent && prior == 0)
                                    e = min(e, distance(delta,3.*pace) + .19);
"""
PACE = """                    // Carry a reliable pace through a short speed change.
                    if (ready && !following && memory.z >= 3. && spread < 2.7 && length(pace) > .26) {
                        float rest = distance(actual, pace);
                        float fast = min(distance(actual, 2.*pace), distance(actual, 3.*pace));
                        float once = distance(actual, 2.*pace + cur((prior+1)&3) - cur(prior));
                        float twice = distance(actual, 3.*pace + cur((prior+2)&3) - cur(prior));
                        float slip = min(once,twice);
                        if (t == prior && fast < .25 && fast < .74*slip && rest > .44 && rest > fast + .20) {
                            older = false; chain = -4.; saved = pace/ratio;
                        }
                    }
"""
FILTER = """        // Use the longer filter only at the tile spacing where the
        // history sampler can use the corrected displacement.
        float dense = smoothstep(6.,8.,min(pc.size.x/128.,pc.size.y/80.));
        vec2 speed = abs(track.zw);
        dense *= smoothstep(1.03,1.12,max(speed.x,speed.y));
        float agree = smoothstep(.66,mix(.94,.88,dense),coherence) * (1. - smoothstep(.60,1.7,spread));
        float aligned = dot(track.zw,instant) / max(length(track.zw) * length(instant),.01);
        float weight = smoothstep(.30,.81,aligned) * (1. - smoothstep(.82,1.55,distance(instant,track.zw)));
        saved = mix(instant,track.zw,(.75 + .15 * dense * smoothstep(1.,5.,memory.z)) * weight * float(track.y == 0.) * agree);
"""
OLD_FILTER = """        float agree = smoothstep(.66,.94,coherence) * (1. - smoothstep(.60,1.7,spread));
        float aligned = dot(track.zw,instant) / max(length(track.zw) * length(instant),.01);
        float weight = smoothstep(.30,.81,aligned) * (1. - smoothstep(.82,1.55,distance(instant,track.zw)));
        saved = mix(instant,track.zw,.75 * weight * float(track.y == 0.) * agree);
"""
DETAIL = """        vec2 speed = abs(avg);
        float confident = smoothstep(1.03,1.12,max(speed.x,speed.y));
        float confidence = .13 + .09 * smoothstep(1.12,1.2,max(speed.x,speed.y)) + (.77 - .09 * confident) * smoothstep(.32,.58,distance(avg,v.xy));
"""


def compose():
    files = swell.sources(swell.profile())
    phase, quad = flint.base.m.PHASE, flint.base.QUAD
    for marker, extra in (
        ("                                e += s == 0", FAST),
        ("                    // Learn pace on ordinary arrivals.", PACE),
    ):
        files[phase] = flint.once(files[phase], marker, extra + marker)
    files[phase] = flint.once(files[phase], OLD_FILTER, FILTER)
    files[quad] = flint.once(
        files[quad],
        "        float confidence = .13 + .77 * smoothstep(.32,.58,distance(avg,v.xy));\n",
        DETAIL,
    )
    return files


def sources(record):
    files = compose()
    if flint.base.r.pins(files) != record["source"]:
        raise ValueError("changed Surf replay")
    return files


def stage(output, tools):
    if output.exists() or output.is_symlink():
        raise FileExistsError(output)
    record = profile()
    files = sources(record)
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        trial = Path(tmp) / "trial"
        flint.beam.stage(trial, tools)
        hashes = flint.base.compile_files("surf", trial / "compositor", tools, files)
        if hashes != record["shaders"]:
            raise ValueError("changed Surf shaders")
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
