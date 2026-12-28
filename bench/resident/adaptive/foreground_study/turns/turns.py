#!/usr/bin/env python3
"""Render procedural camera turns with separate source and scoring images."""
import argparse
from collections import defaultdict
from hashlib import sha256
import json
import os
import re
from pathlib import Path
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
HEIGHTS = (720, 1080)
SERIES = {
    "short": (range(192), ("normal", "reverse")),
    "wide": (range(128), ("normal", "turn", "reverse")),
    "known": (range(180, 256), ("normal", "reverse", "mirror")),
}


def spec(kind, seed):
    """Return seed, horizontal travel, roll, layer variant and interval length."""
    if kind not in SERIES or type(seed) is not int or seed not in SERIES[kind][0]:
        raise ValueError("seed outside the selected series")
    if kind == "known":
        travel = (160, 224, 256, 288, 320, 360, 384, 240)[(5 * seed + 3) % 8]
        roll = (0, 24, -32, 8, -96, 75, 35)[(seed + 1) % 7]
        return seed, travel if seed % 2 else -travel, roll, seed % 5, 2 + (seed // 5) % 3
    if kind == "short":
        key = sha256(f"walk and roll {seed}".encode()).digest()
        travel = (64 + key[0] % 126) * (1 - 2 * (key[1] & 1))
        roll = key[2] * 3 // 2 - 192
    else:
        key = sha256(f"wide tall exposure-{seed}".encode()).digest()
        travel = (200 + key[0]) * (1 if key[1] & 1 else -1)
        roll = key[2] - 128
    return seed, travel, roll, key[3] % 5, 2 + key[4] % 3


def size(height):
    if type(height) is not int or height not in HEIGHTS:
        raise ValueError("unsupported frame height")
    return height * (height * 16 // 9) * 4


def build(height, folder):
    size(height)
    program = folder / f"turns-{height}"
    subprocess.run([os.environ.get("TURNS_CXX", "g++"), "-std=c++17", "-O3", "-Wall", "-Wextra",
                    "-Werror", f"-DRESIDENT_HEIGHT={height}", HERE / "render.cpp", "-o", program], check=True)
    return program


def orient(frames, width, orientation):
    """Take endpoint A, endpoint B and the intervening pictures in chronological order."""
    if orientation == "normal":
        return frames
    if orientation == "reverse":
        return [frames[1], frames[0], *reversed(frames[2:])]
    if orientation not in ("turn", "mirror"):
        raise ValueError("unexpected orientation")

    def pixels(frame):
        # Treat each full RGBA pixel as one element. The native byte order cancels.
        data = memoryview(frame).cast("I")
        if orientation == "turn":
            return data[::-1].tobytes()
        return b"".join(data[x:x+width][::-1].tobytes() for x in range(0, len(data), width))

    return [pixels(frame) for frame in frames]


def digest(*parts):
    value = sha256()
    for part in parts:
        value.update(part)
    return value.hexdigest()


def render(program, height, kind, seed, orientation="normal"):
    """Return the endpoint pair separately from the ordered missing pictures."""
    n = size(height)
    cfg = spec(kind, seed)
    if orientation not in SERIES[kind][1]:
        raise ValueError("orientation outside the selected series")
    gap = cfg[-1]
    raw = subprocess.check_output([program, *map(str, cfg)])
    if raw[:2] != bytes((gap, seed)) or len(raw) != 2 + (gap + 1) * n:
        raise ValueError("unexpected packet")
    frames = [raw[p:p+n] for p in range(2, len(raw), n)]
    a, b, *missing = orient(frames, height * 16 // 9, orientation)
    return a, b, b"".join(missing)


def crown(height):
    size(height)
    cases = json.loads((HERE / "crown.json").read_text())[str(height)]
    selections = [(gap, rank) for gap in (2, 3, 4) for rank in ("median", "largest")]
    if len(cases) != len(selections):
        raise ValueError("Crown requires two pairs per factor")
    seen = set()
    for row, selection in zip(cases, selections, strict=True):
        kind, seed = row["kind"], row["seed"]
        if (kind not in ("short", "wide") or (kind, seed) in seen
                or (spec(kind, seed)[-1], row["selection"]) != selection
                or not re.fullmatch("[0-9a-f]{64}", row.get("sha256", ""))):
            raise ValueError("invalid frozen Crown selection")
        seen.add((kind, seed))
    return cases


def stage(height, output, kind=None, seeds=None, orientation="normal"):
    size(height)
    if output.exists() or output.is_symlink():
        raise FileExistsError(output)
    if kind is None:
        if seeds is not None or orientation != "normal":
            raise ValueError("Crown uses its own frozen seeds and orientation")
        cases = crown(height)
    else:
        if kind not in SERIES or orientation not in SERIES[kind][1]:
            raise ValueError("orientation outside the selected series")
        if not seeds or len(set(seeds)) != len(seeds):
            raise ValueError("provide distinct seeds for the selected series")
        cases = [dict(kind=kind, seed=i) for i in seeds]
    configs = [spec(c["kind"], c["seed"]) for c in cases]
    records = defaultdict(dict)
    receipt = dict(height=height, orientation=orientation, cases={})
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        folder = Path(tmp)
        target = folder / "frames"
        target.mkdir()
        program = build(height, folder)
        for row, cfg in zip(cases, configs, strict=True):
            seed, gap = cfg[0], cfg[-1]
            a, b, missing = render(program, height, row["kind"], seed, orientation)
            name = f"turn_{row['kind']}_{seed:03d}_{orientation}"
            packet = digest(bytes((gap, seed)), a, b, missing)
            if kind is None and packet != row["sha256"]:
                raise ValueError(f"render differs from the frozen Crown packet {name}")
            with (target / (name + ".rgba")).open("xb") as stream:
                for part in (a, missing, b):
                    stream.write(part)
            receipt["cases"][name] = dict(spec=cfg, endpoints_sha256=digest(a, b), packet_sha256=packet)
            records[gap][name] = dict(height=height, frames=gap + 1, rgba=name + ".rgba",
                                      rgba_sha256=digest(a, missing, b))
        for gap, manifest in records.items():
            (target / f"gap{gap}.json").write_text(json.dumps(manifest, indent=2) + "\n")
        (target / "receipt.json").write_text(json.dumps(receipt, indent=2) + "\n")
        target.rename(output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("height", type=int, choices=HEIGHTS)
    parser.add_argument("output", type=Path)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--crown", action="store_true", help="regenerate the six frozen pairs for this height")
    source.add_argument("--series", choices=SERIES)
    parser.add_argument("--seeds", type=int, nargs="+")
    parser.add_argument("--orientation", choices=("normal", "reverse", "turn", "mirror"), default="normal")
    args = parser.parse_args()
    stage(args.height, args.output, args.series, args.seeds, args.orientation)


if __name__ == "__main__":
    main()
