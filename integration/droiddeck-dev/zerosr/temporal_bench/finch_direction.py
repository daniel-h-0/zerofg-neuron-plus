"""Replay the direction-only control separately from the Finch native trial."""

import argparse
import tempfile
from pathlib import Path

import finch_results as results
import recurrent_finch as finch
import wake_results

base = finch.flint.base
QUAD = "d2bd3f0c77b601bfe08d6c34c4a238a6bee0c8b1ae8c1153e5d8a1134eb2361d"
PROGRAM = "7501c8d5e7fd8a3550adea480b5a321c39d114caea2507bb1c9a0333ffab39b9"


def sources():
    """Require evidence of transverse travel in the average as well as the current motion."""
    files = finch.sources(finch.profile())
    files[base.QUAD] = finch.flint.once(
        files[base.QUAD],
        "detailGain = smoothstep(1.,2.,fit.z)",
        "detailGain = smoothstep(.25,.35,min(speedFit.x,speedFit.y)) * smoothstep(1.,2.,fit.z)",
    )
    return files


def profile():
    """Pin the same replay and the one changed shader in native builds."""
    control = finch.profile()
    return {
        "executable": PROGRAM,
        "shaders": {**control["shaders"], "quad": QUAD},
        "source": {
            **control["source"],
            "jsr_acc_quad.vert": "766047ef42e008c3fbfaae3c965702299a0ab84c2fbd9af03e6f3933bfc21be9",
        },
    }


def stage(output, tools):
    if output.exists() or output.is_symlink():
        raise FileExistsError(output)
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        trial = Path(tmp) / "trial"
        finch.flint.beam.stage(trial, tools)
        shaders = base.compile_files(
            "direction", trial / "compositor", tools, sources()
        )
        if shaders != {**finch.profile()["shaders"], "quad": QUAD}:
            raise ValueError("changed direction shaders")
        output.mkdir()
        for f in trial.iterdir():
            f.rename(output / f.name)


def cases(data):
    # These labels are expected outputs for verification only. One executable
    # processes every motion without access to the case or reference labels.
    rows = data["wide"] + data["opposite"] + data["diagonal"]
    results.require(len(rows) == 24)
    for row in rows:
        yield "cove" if row["step"][1] == 0 else "finch", row


def replay(bank, worker, exe):
    control = results.control
    results.require(control.pan.digest(worker) == results.programs()["worker"])
    results.require(control.pan.digest(exe) == PROGRAM)
    data = results.verify(results.read(results.RECORD))
    wake_results.replay_sizes(bank, worker, {"finch": exe}, data["sizes"])
    for reference, row in cases(data):
        control.verify_motion(bank, worker, {reference: exe}, [row])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="action", required=True)
    build = sub.add_parser("stage")
    build.add_argument("output", type=Path)
    build.add_argument("--tools", type=Path, required=True)
    test = sub.add_parser("replay")
    for key in ("bank", "worker", "exe"):
        test.add_argument(key, type=Path)
    args = parser.parse_args()
    if args.action == "stage":
        stage(args.output, args.tools)
    else:
        replay(args.bank, args.worker, args.exe)
