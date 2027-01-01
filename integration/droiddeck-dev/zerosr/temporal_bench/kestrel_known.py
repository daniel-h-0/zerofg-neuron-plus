"""Give the historical Full control the exact projection in uninterrupted pans.

The ordinary clock and a control with the correct label both read the
same jittered images. Leave the spatial computation, integration filter,
history writes and exposure order untouched. Never use this control on
a disruption test. An unreported skip can change the correct label.
"""

import argparse
import hashlib
import os
import runpy
import shutil
import subprocess
import tempfile
from pathlib import Path

import kestrel_sweep as sweep
from recurrent_checks import digest, require

PROGRAM = {
    "before": "71d5ddadbe23d3abcdd5ce0f097b58fbbc2b61ab26dc3c8d7bdb9a3973c32671",
    "flags": ["-O"],
    "after": "94b212a277671bee4c6cabcb6049c08c97c770ee5a26d843d485a1bbf26254a0",
    "base": "c23a0205af366085b3e313eb43e7924c9a0f0897af9b1ed4fc0e67d30402906e",
    "known": "dfe4e0d39c77d304d2dc4745f4d7db3bc36942f006455fa2f47e53b9dc10d348",
}


def compile_phase(folder, tools, pin):
    shader = "jsr_acc_phase.frag"
    path = folder.parent / "phase.spv"
    subprocess.run(
        [tools / "glslc", *PROGRAM["flags"], folder / shader, "-o", path], check=True
    )
    subprocess.run([tools / "spirv-val", "--target-env", "vulkan1.0", path], check=True)
    binary = path.read_bytes()
    require(hashlib.sha256(binary).hexdigest() == PROGRAM[pin])
    render = runpy.run_path(
        str(Path(__file__).resolve().parents[1] / "tests/resolve/check.py")
    )["header"]
    return render(shader, binary)


def patch(path, marker, replacement):
    text = path.read_text()
    require(text.count(marker) == 1)
    path.write_text(text.replace(marker, replacement))


def build(original, cpp, tools, target):
    """Require the exact baseline program before changing one decision."""
    with tempfile.TemporaryDirectory() as d:
        folder = Path(d)
        for name in ("compositor", "temporal_bench", "npu_sr"):
            shutil.copytree(original / name, folder / name)
        src = folder / "compositor"
        # Use Full's split feature load on the laptop, as in the original replay.
        patch(src / "jitter_sr_hook.h", "if (!jsr_grid15_split())", "if (0)")
        header = src / "jsr_acc_phase_frag.h"
        require(compile_phase(src, tools, "before") == header.read_text())

        def link(tag):
            program = folder / tag
            subprocess.run(
                ["sh", folder / "temporal_bench/build_chain.sh", cpp, program],
                env={
                    **os.environ,
                    "LIVE_REPLAY": "0",
                    "ZERO_POST_MOTION": "0",
                    "REPLAY_DRIVER": "0",
                },
                check=True,
            )
            require(sweep.pan.digest(program) == PROGRAM[tag])
            return program

        link("base")
        marker = "            if (t != prior) { sum = vec4(-COOL); doubt = true; }"
        patch(
            src / "jsr_acc_phase.frag",
            marker,
            "            t=0; older=false;\n" + marker,
        )
        header.write_text(compile_phase(src, tools, "after"))
        program = link("known")
        with target.open("xb") as stream:
            stream.write(program.read_bytes())
        target.chmod(0o700)


def verify(record, raw):
    require(set(record) == {"program", "rows"} and record["program"] == PROGRAM)
    require(PROGRAM["base"] == raw["programs"]["full"])
    refs = [r for r in raw["fields"] if r["sheet"] == sweep.SHEET]
    require(len(record["rows"]) == len(refs) == len(sweep.REPEAT))
    for row, ref, i in zip(record["rows"], refs, sweep.REPEAT, strict=True):
        require(set(row) == {"index", "truth", "inputs", "results"})
        require(row["index"] == i)
        require(all(row[k] == ref[k] for k in ("inputs", "index", "truth")))
        require(set(row["results"]) == {"full", "exact_full"})
        standard = row["results"]["full"]
        fixed = row["results"]["exact_full"]
        require(standard == ref["results"]["full"])
        require(set(fixed) == {"metrics", "picture", "phase"})
        digest(fixed["picture"])
        require(fixed["phase"] == "0" * 25)
        require(len(fixed["metrics"]) == 6)
        for number, (a, b) in enumerate(
            zip(fixed["metrics"], standard["metrics"], strict=True)
        ):
            sweep.glide.vector(a, len(b), signed=number == 4)
        require(fixed["metrics"][5] == standard["metrics"][5])
        if fixed["phase"] == standard["phase"]:
            require(fixed == standard)
        else:
            require(fixed["picture"] != standard["picture"])


def replay(bank, worker, program, raw, index=None):
    require(sweep.pan.digest(worker) == raw["programs"]["worker"])
    require(sweep.pan.digest(program) == PROGRAM["known"])
    if index is not None:
        require(index in sweep.REPEAT)
    images = sweep.pan.load_validation(bank)
    for row in raw["known"]["rows"]:
        if index is not None and index != row["index"]:
            continue
        actual = sweep.run(
            images, worker, {"exact_full": (program, "full")}, row["index"]
        )
        require(
            actual == dict(row, results={"exact_full": row["results"]["exact_full"]})
        )
        print("Verified known projection", row["index"], flush=True)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    commands = cli.add_subparsers(dest="action", required=True)
    a = commands.add_parser("build")
    for key in ("original", "cpp", "tools", "target"):
        a.add_argument(key, type=Path)
    a = commands.add_parser("replay")
    for key in ("bank", "worker", "program"):
        a.add_argument(key, type=Path)
    a.add_argument("--only", type=int)
    args = cli.parse_args()
    if args.action == "build":
        build(args.original, args.cpp, args.tools, args.target)
    else:
        import kestrel_results as audit

        raw = audit.read(audit.RECORD)
        audit.verify(raw)
        replay(args.bank, args.worker, args.program, raw, index=args.only)
