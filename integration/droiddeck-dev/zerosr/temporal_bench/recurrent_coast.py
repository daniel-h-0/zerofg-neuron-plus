"""Build Coast on Flint for the replay and optional Android native trial."""

import argparse
import json
import tempfile
from pathlib import Path

import recurrent_flint as flint

RECORD = Path(__file__).with_suffix(".json")


# The optical flow uses input pixels. The additional support threshold
# only applies when the two release hypotheses differ measurably.
RELEASE = """                        // A two-repeat release can put the next and third samples
                        // almost on top of each other. Relax the queue test
                        // only when motion separates and supports that choice.
                        vec2 jump = caught - paused + advance;
                        float separation = distance(pace, jump);
                        float margin = smoothstep(.18,.32,separation);
                        float queueCost = distance(actual, pace);
                        float jumpCost = distance(actual, jump);
                        float support = clamp((jumpCost - queueCost) * 3., 0., 1.);
                        float threshold = .69 + .28 * margin * support;
                        if (max(a,b) > .25) {
                            t = a < threshold * b ? prior : resume;"""
ALIGN = """    // Lead only fast, oblique scene motion. Do this once for the quad.
    // Preserve raw flow for tracking and for the next phase decision.
    float ratio = (pc.size.x / pc.size.z) * (pc.size.y / pc.size.w);
    float band = smoothstep(.40,.432,ratio) * (1. - smoothstep(.456,.50,ratio));
    float diagonal = smoothstep(.30,.51,min(abs(v.x),abs(v.y)));
    // The phase pass samples an 8 by 5 lattice on 16-pixel flow tiles.
    // Reduce extrapolation when the sampled neighborhoods are close.
    float spacing = min(pc.size.x / 128., pc.size.y / 80.);
    float lead = diagonal * smoothstep(.86,1.27,length(v.xy)) * smoothstep(3.,6.,spacing);
    if (pc.cfg.w > .5 && distance(move,pc.jit.xy) < .05)
        travel.xy *= 1. + .016 * lead * band * part * travel.w;"""


def profile(recovery_only=False):
    record = json.loads(RECORD.read_bytes())
    if recovery_only:
        prior = json.loads(flint.RECORD.read_bytes())
        quad = flint.base.QUAD
        record["source"][quad] = prior["source"][quad]
        record["shaders"]["quad"] = prior["shaders"]["quad"]
        record["executable"] = (
            "208728241af728a48dd7f8d3fc058d09c2f5ea0200d7bae636055b2faa86bb5c"
        )
    return record


def sources(record, *, recovery_only=False):
    files = flint.sources(json.loads(flint.RECORD.read_bytes()))
    phase = flint.base.m.PHASE
    quad = flint.base.QUAD
    files[phase] = flint.once(
        files[phase],
        """                        if (max(a,b) > .25) {
                            t = a < .69 * b ? prior : resume;""",
        RELEASE,
    )
    anchor = "    moved = pc.jit.zw - texelFetch(u_phase, ivec2(1, 0), 0).xy;"
    if not recovery_only:
        files[quad] = flint.once(files[quad], anchor, anchor + "\n" + ALIGN)
    if flint.base.r.pins(files) != record["source"]:
        raise ValueError("changed Coast replay")
    return files


def stage(output, tools, *, recovery_only=False):
    if output.exists() or output.is_symlink():
        raise FileExistsError(output)
    record = profile(recovery_only)
    files = sources(record, recovery_only=recovery_only)
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        trial = Path(tmp) / "trial"
        flint.beam.stage(trial, tools)
        hashes = flint.base.compile_files("coast", trial / "compositor", tools, files)
        if hashes != record["shaders"]:
            raise ValueError("changed Coast shaders")
        output.mkdir()
        for f in trial.iterdir():
            f.rename(output / f.name)
    return hashes


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("output", type=Path)
    p.add_argument("--tools", type=Path, required=True)
    p.add_argument(
        "--recovery-only",
        action="store_true",
        help="keep Flint motion and change only the two-repeat decision",
    )
    args = p.parse_args()
    print(
        json.dumps(
            stage(args.output, args.tools, recovery_only=args.recovery_only),
            sort_keys=True,
        )
    )
