"""Isolate the low-range luma correction on top of Wren."""

import argparse
from pathlib import Path

import recurrent_wren as wren

PROGRAM = "968604c55a01c3e3dc79080e8b5d888ba0859eaa62f09df87fc9c55714ba400e"
FRAGMENT = "7b45c82a286b0c58f064597820e001d9fcd2c5a1b1978537e2d0df769adcfe3a"


def profile():
    base = wren.profile()
    return {
        "executable": PROGRAM,
        "source": {**base["source"], "jsr_acc.frag": FRAGMENT},
        "shaders": {
            **base["shaders"],
            "any": "d6787a359cc6989953d0e03439f34073cd9c82fd31573201c5890684ac4862f4",
            "show_any": "8517588e0312c495f621f7f207582cd6f68be563a9ea2f439d79e9841f784d81",
        },
    }


def sources():
    files = wren.sources(wren.profile())
    frag = wren.flint.base.r.FRAGMENT
    # At most 18% towards the aligned, validity-weighted luma samples.
    # Fade to zero above ten codes. The history store is unchanged.
    anchor = "shown.x += arcGate * detailGain"
    files[frag] = wren.flint.once(
        files[frag],
        anchor,
        """shown.x += band * usage * detailGain * (1. - smoothstep(3.,10.,range*255.)) * dot(clean,vec4(.045));
            """
        + anchor,
    )
    if wren.flint.base.r.pins(files) != profile()["source"]:
        raise ValueError("changed smooth replay")
    return files


def stage(output, tools):
    return wren.stage_trial(output, tools, "smooth", profile(), sources())


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--tools", type=Path, required=True)
    a = parser.parse_args()
    stage(a.output, a.tools)
