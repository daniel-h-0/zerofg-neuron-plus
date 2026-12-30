"""Control for Flint's preference for catching up on release."""

import argparse
import json
import tempfile
from pathlib import Path

import recurrent_flint as flint

RECORD = Path(__file__).with_suffix(".json")


def sources(record):
    files = flint.sources(json.loads(flint.RECORD.read_bytes()))
    phase = flint.base.m.PHASE
    # Ask for the same 16% advantage in either direction. On a close
    # call keep the decision already made by the motion estimator.
    fragment = flint.once(
        files[phase],
        "if (max(a,b) > .25) {",
        "if (max(a,b) > .25 && min(a,b) < .84 * max(a,b)) {",
    )
    files[phase] = flint.once(
        fragment, "t = a < .69 * b ? prior : resume;", "t = a < b ? prior : resume;"
    )
    if flint.base.r.pins(files) != record["source"]:
        raise ValueError("changed Margin replay")
    return files


def stage(output, tools):
    if output.exists() or output.is_symlink():
        raise FileExistsError(output)
    record = json.loads(RECORD.read_bytes())
    files = sources(record)
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        trial = Path(tmp) / "trial"
        flint.beam.stage(trial, tools)
        hashes = flint.base.compile_files("margin", trial / "compositor", tools, files)
        if hashes != record["shaders"]:
            raise ValueError("changed Margin shaders")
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
