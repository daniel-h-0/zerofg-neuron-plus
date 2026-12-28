#!/usr/bin/env python3
"""Two rotation paths through identical observable endpoint pictures."""
import argparse
from collections import defaultdict
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile

import turns

HERE = Path(__file__).resolve().parent
BASE_RENDERER = "68422bd6b95c3a0b0564ad035d99ca94940e21278482b74b9a3a06b89029b4fc"
SPLITS = {"development": tuple(range(182, 212, 5)), "held": tuple(range(217, 257, 5))}


def fixed_source():
    """Keep the frozen renderer in place and adapt only the camera transform."""
    raw = (turns.HERE / "render.cpp").read_bytes()
    if turns.digest(raw) != BASE_RENDERER:
        raise ValueError("the turn renderer changed, review the fixed-axis hooks before replay")
    code = raw.decode("utf-8")
    hooks = (
        ("if (gap < 2 ||", "if (kind || seed % 5 != 2 || gap < 2 ||"),
        ("    float cc =", "    FixedAxis pose(time, shift, roll, W, f);\n    float cc ="),
        ("            float cast =", "            pose.apply(ux, uy, X, Y, Z);\n            float cast ="),
    )
    for anchor, addition in hooks:
        if code.count(anchor) != 1:
            raise ValueError("unexpected camera transform")
        code = code.replace(anchor, addition)
    return '#include "fixed_axis.h"\n' + code


def build_fixed(height, folder):
    turns.size(height)
    program = folder / f"fixed-{height}"
    source = folder / f"fixed-{height}.cpp"
    source.write_text(fixed_source())
    subprocess.run([os.environ.get("TURNS_CXX", "g++"), "-std=c++17", "-O3", "-Wall", "-Wextra",
                    "-Werror", f"-DRESIDENT_HEIGHT={height}", "-I", HERE, source, "-o", program], check=True)
    return program


def schedule(height, split):
    turns.size(height)
    rows = json.loads((HERE / "paths.json").read_text())
    expected = [(label, seed) for label, seeds in SPLITS.items() for seed in seeds]
    if split not in SPLITS or len(rows) != len(expected):
        raise ValueError("unexpected path schedule")
    result = []
    for (label, seed), row in zip(expected, rows, strict=True):
        cfg = row["arguments"]
        if (row["set"] != label or len(cfg) != 4 or any(type(v) is not int for v in cfg)
                or cfg[0] != seed or not 0 < abs(cfg[1]) <= 455 or not -192 <= cfg[2] <= 191
                or cfg[2] == 0 or cfg[3] not in (2, 3, 4)):
            raise ValueError("invalid coupled rotation")
        hashes = row[str(height)]
        if (set(hashes) != {"euler", "fixed"} or hashes["euler"] == hashes["fixed"]
                or any(not re.fullmatch("[0-9a-f]{64}", v) for v in hashes.values())):
            raise ValueError("invalid path checksums")
        if split == label:
            result.append((cfg, hashes))
    return result


def render(programs, height, cfg, hashes):
    size = turns.size(height)
    seed, shift, roll, gap = cfg
    images = {}
    for label in ("euler", "fixed"):
        data = subprocess.check_output([programs[label], *map(str, (seed, shift, roll, 0, gap))])
        if (data[:2] != bytes((gap, seed)) or len(data) != 2 + (gap + 1) * size
                or turns.digest(data) != hashes[label]):
            raise ValueError(f"unexpected {label} packet at seed {seed}")
        images[label] = memoryview(data)[2:]
    end = 2 * size
    if images["euler"][:end] != images["fixed"][:end] or images["euler"][end:] == images["fixed"][end:]:
        raise ValueError("the two paths require equal endpoints and distinct intermediate pictures")
    return images


def stage(height, split, output=None):
    rows = schedule(height, split)
    size = turns.size(height)
    if output is not None and (output.exists() or output.is_symlink()):
        raise FileExistsError(output)
    records = defaultdict(dict)
    receipt = dict(height=height, split=split, cases={})
    with tempfile.TemporaryDirectory(dir=output.parent if output else None) as tmp:
        folder = Path(tmp)
        target = folder / "frames"
        target.mkdir()
        programs = {"euler": turns.build(height, folder), "fixed": build_fixed(height, folder)}
        for cfg, hashes in rows:
            seed, shift, roll, gap = cfg
            for label, frames in render(programs, height, cfg, hashes).items():
                name = f"path_{seed}_{label}"
                a, b, missing = frames[:size], frames[size:2*size], frames[2*size:]
                receipt["cases"][name] = dict(spec=cfg, endpoints_sha256=turns.digest(a, b), packet_sha256=hashes[label])
                if output is None:
                    continue
                with (target / (name + ".rgba")).open("xb") as stream:
                    for part in (a, missing, b):
                        stream.write(part)
                records[gap][name] = dict(height=height, frames=gap + 1, rgba=name + ".rgba",
                                          rgba_sha256=turns.digest(a, missing, b))
        if output is not None:
            for gap, manifest in records.items():
                (target / f"gap{gap}.json").write_text(json.dumps(manifest, indent=2) + "\n")
            (target / "receipt.json").write_text(json.dumps(receipt, indent=2) + "\n")
            target.rename(output)
    return receipt


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("height", type=int, choices=turns.HEIGHTS)
    parser.add_argument("split", choices=SPLITS)
    parser.add_argument("--output", type=Path, help="save chronological RGBA8 and gap manifests")
    args = parser.parse_args()
    result = stage(args.height, args.split, args.output)
    print(f"Verified {len(result['cases']) // 2} identical endpoint pairs at {args.height}p, two paths each.")
