"""Stage Finch from the Cove control without changing the default build."""

import argparse
import json
import tempfile
from pathlib import Path

import numpy as np
import recurrent_cove as cove

flint = cove.flint
RECORD = Path(__file__).with_suffix(".json")


def profile():
    return json.loads(RECORD.read_bytes())


VOUT = "layout(location = 6) flat out float portion;"
VIN = "layout(location = 6) flat in float portion;"
GATE = """
        // Wait for a second measurement before adding learned texture.
        // Evaluate the window once per vertex for the whole picture.
        vec2 speedXY = abs(travel.xy);
        detailGain = smoothstep(1.,2.,fit.z) * smoothstep(6.,8.,spacing)
                   * smoothstep(1.14,1.22,max(speedXY.x,speedXY.y))
                   * (1. - smoothstep(.66,.76,min(speedXY.x,speedXY.y)))
                   * smoothstep(.13,.34,min(speedXY.x,speedXY.y));"""
INIT = "    portion = part;"
READY = "        float partGrid = length(travel.xy-round(travel.xy));"
DECISION = """                            // A clean, collinear speed change can mimic a full lap.
                            float lateral = abs(dot(actual,vec2(-pace.y,pace.x)));
                            bool surge = spread < .08 && lateral < .16*length(pace);
                            if (!surge && (lap < .94*triple || (lap < .97*fast && lap < 1.04*triple))) {
                                // A pair of short skips can look like a single long one.
                                float pair = matchCost(offset+cur(2)+3.*pace);
                                t = spread > .5 && distance(actual,4.*pace+cur(1)) < .20 && lap > .84*pair ? 2 : 3;"""
START = """                            if (lap < .94*triple || (lap < .97*fast && lap < 1.04*triple)) {
                                t = 3;"""
ANCHOR = (
    "            shown.x += arcGate * clamp(.94 * correction, -11./255., 11./255.);"
)


def project(weights):
    """Learned rank-two residual over the same local taps and state as Arc."""
    left, right = (np.asarray(weights[k], dtype=float) for k in ("left", "right"))
    if (
        set(weights) != {"left", "right"}
        or left.shape != (24, 2)
        or right.shape != (2, 12)
        or not np.isfinite(left).all()
        or not np.isfinite(right).all()
    ):
        raise ValueError("invalid Finch factors")

    def term(values, key):
        return " + ".join(
            "dot(vec4("
            + ", ".join(f"{x:.8e}" for x in values[i : i + 4])
            + f"), {key}{i // 4})"
            for i in range(0, len(values), 4)
        )

    return " +\n                ".join(
        f"({term(l, 'tap')}) * ({term(r, 'state')})"
        for l, r in zip(left.T, right, strict=True)
    )


def compose(record=None):
    if record is None:
        record = profile()
    files = cove.sources(cove.profile())
    phase, frag = flint.base.m.PHASE, flint.base.r.FRAGMENT
    files[phase] = flint.once(files[phase], START, DECISION)
    quad = flint.base.QUAD
    vertex = flint.once(
        files[quad], VOUT, VOUT + "\nlayout(location = 7) flat out float detailGain;"
    )
    vertex = flint.once(vertex, INIT, INIT + "\n    detailGain = 0.;")
    files[quad] = flint.once(vertex, READY, GATE + "\n" + READY)
    files[frag] = flint.once(
        files[frag], VIN, VIN + "\nlayout(location = 7) flat in float detailGain;"
    )
    # Preserve the stored estimate. Apply only to the visible luma.
    change = (
        ANCHOR
        + """
            mediump float detail = """
        + project(record["weights"])
        + """;
            shown.x += arcGate * detailGain * clamp(0.47 * detail, -6./255., 6./255.);"""
    )
    files[frag] = flint.once(files[frag], ANCHOR, change)
    return files


def sources(record):
    files = compose(record)
    if flint.base.r.pins(files) != record["source"]:
        raise ValueError("changed Finch replay")
    return files


def stage(output, tools):
    if output.exists() or output.is_symlink():
        raise FileExistsError(output)
    record = profile()
    files = sources(record)
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        trial = Path(tmp) / "trial"
        flint.beam.stage(trial, tools)
        hashes = flint.base.compile_files("finch", trial / "compositor", tools, files)
        if hashes != record["shaders"]:
            raise ValueError("changed Finch shaders")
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
