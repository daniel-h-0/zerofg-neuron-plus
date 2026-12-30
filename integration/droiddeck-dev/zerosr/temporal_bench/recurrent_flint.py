"""Build Flint from the pinned Beam sources. No Android defaults change."""

import argparse
import json
import tempfile
from pathlib import Path

import recurrent_beam as beam

base = beam.base
once = beam.once
RECORD = Path(__file__).with_suffix(".json")

# Eight taps per batch shorten live ranges without reordering the 40 additions.
GROUPED = """[[dont_unroll]] for (int base = 0; base < 40; base+=8) [[unroll]] for (int j=0; j<8; j++) { int i=base+j;"""

# The displacement is in source pixels. The pair texture is quarter size.
# Move both lookups by half the displacement to avoid blurring only one.
COST = """float matchCost(vec2 shift) {
    vec2 uv = 1. / vec2(textureSize(u_pair,0));
    vec2 h = .125 * shift * uv;
    float loss = 0.;
    [[dont_unroll]] for (int n=0; n<96; ++n) {
        vec2 p = .06 + .88 * fract(vec2(.754877666,.56984029) * (float(n)+.5));
        float err = textureLod(u_pair,p-h,0.).r - textureLod(u_pair,p+h,0.).g;
        loss += min(.08, abs(err));
    }
    return loss;
}
"""

# Exactly two repeats leave a half-cycle ambiguity. Compare resuming
# at the old pace with taking three steps and restoring the phase.
# On an informative pair require a 31% residual advantage for resuming.
# On a flat pair leave the existing decision alone.
RESUME = """                    if (releasing && track.y > 1.5 && track.y < 2.5) {
                        int resume = (prior + int(track.y)) & 3;
                        vec2 paused = seen + cur(prior) - pc.jit.xy;
                        vec2 caught = seen + cur(resume) - pc.jit.xy;
                        vec2 advance = (1. + track.y)*pace;
                        float a = matchCost(paused + pace);
                        float b = matchCost(caught + advance);
                        if (max(a,b) > .25) {
                            t = a < .69 * b ? prior : resume;
                            older=false; chain=-5.;
                            saved=pace/ratio;
                        }
                    }
"""

# Reserve extra current-frame detail for fast horizontal pans. On a
# diagonal lean more on the prior estimate, after removing the part
# already contributed by the slow-motion branch.
DETAIL = """            // On slow diagonal motion the preceding focus term already
            // boosts cubic retention. Limit the overlap as it rises.
            float coupled = stableFlow * smoothstep(.055, .55, focus) * (1. - smoothstep(.87, 1.13, speed));
            alpha += 0.17 * coupled * (.92 - alpha);
            spatial += 0.14 * coupled;
            cubic += -0.26 * coupled * (cubic - M);
            float sweep = stableFlow * smoothstep(1.16, 1.51, speed);
            float fastLock = sweep * (1. - smoothstep(.12,.38,abs(travel.y)));
            alpha += .48 * stableFlow * (.92 - alpha) - .065 * fastLock + .12 * (.92 - alpha) * (sweep-fastLock);
            spatial += .185 * fastLock;
            cubic += .08 * fastLock * (cubic-M);"""


def sources(record, *, check=True):
    files = beam.sources(json.loads(beam.RECORD.read_bytes()))
    phase = files[base.m.PHASE]
    loop = "[[unroll]] for (int i = 0; i < 40; i++) {"
    if phase.count(loop) != 2:
        raise ValueError("changed phase loops")
    phase = phase.replace(loop, GROUPED, 1)
    phase = once(phase, "void main() {", COST + "void main() {")
    # Keep the last accepted phase in the absence of fresh conflicting
    # evidence. Use a larger margin when reconsidering a recent correction.
    phase = once(
        phase, "following || prior != 0 || t != prior", "following || t != prior"
    )
    phase = once(
        phase,
        "bestLoss < .52 && costs[t] > .085",
        "bestLoss < .46 && costs[t] > (following ? .21 : .135)",
    )
    start = "                    // Learn pace on ordinary arrivals."
    files[base.m.PHASE] = once(phase, start, RESUME + start)
    files[base.r.FRAGMENT] = once(
        files[base.r.FRAGMENT],
        "            alpha += .48 * stableFlow * (.92 - alpha);",
        DETAIL,
    )
    if check and base.r.pins(files) != record["source"]:
        raise ValueError("changed Flint replay")
    return files


def stage(output, tools):
    if output.exists() or output.is_symlink():
        raise FileExistsError(output)
    record = json.loads(RECORD.read_bytes())
    files = sources(record)
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        trial = Path(tmp) / "trial"
        beam.stage(trial, tools)
        hashes = base.compile_files("flint", trial / "compositor", tools, files)
        if hashes != record["shaders"]:
            raise ValueError("changed Flint shaders")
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
