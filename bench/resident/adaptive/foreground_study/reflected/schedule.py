#!/usr/bin/env python3
"""Render a deterministic camera test from two local, tightly packed RGBA8 frames."""
import argparse
from collections import defaultdict
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile


HERE = Path(__file__).resolve().parent
HEIGHTS = (720, 1080)


def spec(seed):
    """Return the shared CPU and GPU schedule as seed, travel, roll, layer, gap."""
    if type(seed) is not int or not 0 <= seed <= 255:
        raise ValueError("expected a one-byte seed")
    key = hashlib.sha256(f"holdout reflected bilinear scene {seed}".encode()).digest()
    travel = (12 + key[0] % 156) * (1 - 2 * (key[1] & 1))
    roll = key[2] % 120 - 60 if seed % 3 else key[2] % 16 - 8
    return seed, travel, roll, key[3] % 5, 2 + key[4] % 3


def frame_bytes(height):
    if type(height) is not int or height not in HEIGHTS:
        raise ValueError("unsupported height")
    return height * (height * 16 // 9) * 4


def build(height, folder):
    frame_bytes(height)
    program = folder / f"grade-{height}"
    subprocess.run([os.environ.get("REFLECTED_CXX", "g++"), "-std=c++17", "-O3", "-ffp-contract=off",
                    "-Wall", "-Wextra", "-Werror", f"-DRESIDENT_HEIGHT={height}",
                    HERE / "grade.cpp", "-o", program], check=True)
    return program


def render(program, height, seed, texture):
    """Keep the two inputs separated from the held-out phases."""
    cfg = spec(seed)
    size = frame_bytes(height)
    if len(texture) != size:
        raise ValueError("unexpected RGBA8 byte count")
    packet = subprocess.check_output([program, *map(str, cfg)], input=texture)
    gap = cfg[-1]
    if packet[:2] != bytes([gap, seed]) or len(packet) != 2 + (gap + 1) * size:
        raise ValueError("unexpected camera packet")
    return packet[2:2 + size], packet[2 + size:2 + 2 * size], packet[2 + 2 * size:]


def digest(*chunks):
    value = hashlib.sha256()
    for chunk in chunks:
        value.update(chunk)
    return value.hexdigest()


def stage(height, inputs, seeds, output):
    size = frame_bytes(height)
    if output.exists() or output.is_symlink():
        raise FileExistsError(output)
    if len(inputs) != 2 or any(p.stat().st_size != size for p in inputs):
        raise ValueError("expected two raw RGBA8 input frames at the selected height")
    if not seeds or len(set(seeds)) != len(seeds):
        raise ValueError("choose a nonempty list of distinct seeds")
    choices = [spec(i) for i in seeds]
    textures = [p.read_bytes() for p in inputs]
    records = defaultdict(dict)
    evidence = dict(height=height, textures=[digest(t) for t in textures], cases={})
    with tempfile.TemporaryDirectory(dir=output.parent) as folder:
        tmp = Path(folder)
        target = tmp / "study"
        target.mkdir()
        program = build(height, tmp)
        for cfg in choices:
            seed, _, _, _, gap = cfg
            source = (seed // 4) % 2
            a, b, phases = render(program, height, seed, textures[source])
            name = f"reflected_{seed:03d}"
            path = target / (name + ".rgba")
            with path.open("xb") as stream:
                for data in (a, phases, b):
                    stream.write(data)
            records[gap][name] = dict(height=height, frames=gap + 1, rgba=path.name,
                                      rgba_sha256=digest(a, phases, b))
            evidence["cases"][name] = dict(spec=cfg, texture=source, endpoints_sha256=digest(a, b),
                                           packet_sha256=digest(bytes([gap, seed]), a, b, phases))
        for gap, data in records.items():
            (target / f"gap{gap}.json").write_text(json.dumps(data, indent=2) + "\n")
        (target / "receipt.json").write_text(json.dumps(evidence, indent=2) + "\n")
        target.rename(output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("height", type=int, choices=HEIGHTS)
    parser.add_argument("texture", type=Path, nargs=2)
    parser.add_argument("output", type=Path)
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--seeds", type=int, nargs="+")
    group.add_argument("--all", action="store_true", help="render the 96 fixed cases")
    args = parser.parse_args()
    stage(args.height, args.texture, list(range(96)) if args.all else args.seeds, args.output)


if __name__ == "__main__":
    main()
