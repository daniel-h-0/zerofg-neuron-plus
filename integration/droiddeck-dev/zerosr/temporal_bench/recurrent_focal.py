"""Stage Focal's motion-conditioned display and rapid skip recovery on Crest."""

import argparse
import json
import tempfile
from pathlib import Path

import numpy as np
import recurrent_crest as crest

base = crest.base
RECORD = Path(__file__).with_suffix(".json")
RANKS = {"vertical": 3, "across": 3, "fast": 2}

# Recover an early missed projection before the regular follow-up rules
# run. This only considers advancing one extra step from normal cadence.
FIRST_JUMP = """                // A prior projection may cancel most of one jump. Consider
                // its displacement even if the vote was too weak to advance.
                if (!following && prior == 0 && lastFlow.w > .76 && lastFlow.z < .69
                        && speed > .33 && spread < 2.6 && lead != prior && steady > .16
                        && cost < min(.51, .78 * steady) && lead == 1
                        && (own < .11 * all || (speed > .6 && own < .18 * all && cost < .18))
                        && (length(raw) > .26 || (length(raw) > .09 && steady > .29))) {
                    t = lead; older = false;
                    chain = -5.; saved = mix(step,picked,.32);
                }
"""

# The vertical window ends well before the fast-motion transition.
# Blend the three linear corrections to the gain layer before clipping.
DETAIL = """        vec2 axis = abs(travel.xy);
        float upDown = (1. - smoothstep(.12, .32, axis.x)) * (1. - smoothstep(.55, .72, axis.y));
        float shake = smoothstep(.16, .44, min(axis.x, axis.y));
        float amount = (1. - smoothstep(1.06, 1.57, length(axis))) * (1. - shake);
        float across = 1.0 * (1. - upDown) * amount;
        if (upDown > 0.) {
            delta += upDown * (@vertical@);
        }
        if (across > 0.) {
            delta += across * (@across@);
        }
        if (amount < 1.) {
            delta += (1. - amount) * (@fast@);
        }
"""


def adapter(params, rank):
    """Project Crest's hidden and detail vectors to a common small rank."""
    left, right = (np.asarray(params[k], dtype=float) for k in ("left", "right"))
    if (
        left.shape != (16, rank)
        or right.shape != (rank, 13)
        or not np.isfinite(left).all()
        or not np.isfinite(right).all()
    ):
        raise ValueError("invalid Focal adapter")

    def dot(x, key):
        def vec(start):
            return "vec4(" + ",".join(f"{a:.8e}" for a in x[start : start + 4]) + ")"

        return " + ".join(f"dot({vec(i * 4)}, {key}{i})" for i in range(len(x) // 4))

    return " +\n            ".join(
        f"({dot(r[:-1], 'ridge')} + {r[-1]:.8e}) * ({dot(l, 'val')})"
        for l, r in zip(left.T, right, strict=True)
    )


def sources(record, *, check=True):
    files = crest.sources(json.loads(crest.RECORD.read_bytes()))
    weights = record["adapters"]
    if weights.keys() != RANKS.keys():
        raise ValueError("missing or unknown Focal adapter")
    detail = DETAIL
    for key, rank in RANKS.items():
        detail = base.r.once(detail, f"@{key}@", adapter(weights[key], rank))
    for name, anchor, block in (
        (base.m.PHASE, "                if (believable && newer", FIRST_JUMP),
        (base.r.FRAGMENT, "        shown.x += clamp(delta,-11./255.,11./255.)", detail),
    ):
        files[name] = base.r.once(files[name], anchor, block + anchor)
    if check and base.r.pins(files) != record["source"]:
        raise ValueError("changed Focal replay")
    return files


def stage(output, tools):
    if output.exists() or output.is_symlink():
        raise FileExistsError(output)
    record = json.loads(RECORD.read_bytes())
    files = sources(record)
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        t = Path(tmp) / "trial"
        crest.stage(t, tools)
        hashes = base.compile_files("focal", t / "compositor", tools, files)
        if hashes != record["shaders"]:
            raise ValueError("changed Focal shaders")
        output.mkdir()
        for f in t.iterdir():
            f.rename(output / f.name)
    return hashes


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("output", type=Path)
    p.add_argument("--tools", type=Path, required=True)
    args = p.parse_args()
    print(json.dumps(stage(args.output, args.tools), sort_keys=True))
