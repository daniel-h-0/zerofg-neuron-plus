"""Render and verify a separate turn schedule with four foreground types."""
import argparse
import csv
from hashlib import sha256
import json
from pathlib import Path
import subprocess
import tempfile
from contextlib import ExitStack

import turns


ORIENTATIONS = ("normal", "reverse", "turn", "mirror")
SCHEDULE = "c691c8ffd617c91642b5b1061e1e2ddb4e822625c79e15543c99e4739495fcd8"
PACKETS = {
    720: "dd5e65937b1fb4e1aa3d563c431507349673c31f0097b09160a2ea5ac48fae32",
    1080: "e84c5e9bce4090c3e2a860c3b68db53a1f61828f5d06c81118da2be6527b0c01",
}
HERE = Path(__file__).resolve().parent
FIELDS = "height id kind gap phase zone pixels changed added fixed rgb severe temporal flicker gradient edges inside internal cross boundary".split()


def digest(rows):
    return turns.digest((json.dumps(rows, indent=2) + "\n").encode())


def layout():
    rows = []
    for layer in range(1, 5):
        for gap in (2, 3, 4):
            for sign in (-1, 1):
                for orientation in range(len(ORIENTATIONS)):
                    key = sha256(f"foreground helper {layer} {gap} {sign} {orientation}".encode()).digest()
                    rows.append(dict(
                        id=len(rows), seed=key[0], speed=sign * (168 + key[1] * 17 % 275),
                        spin=(1 if key[2] & 1 else -1) * (23 + key[3] * 11 % 155),
                        layer=layer, gap=gap, orientation=orientation,
                    ))
    if digest(rows) != SCHEDULE:
        raise ValueError("Unexpected turn schedule")
    return rows


def render(program, height, item):
    size = turns.size(height)
    args = tuple(item[k] for k in ("seed", "speed", "spin", "layer", "gap"))
    raw = subprocess.check_output([program, *map(str, args)])
    if raw[:2] != bytes((item["gap"], item["seed"])) or len(raw) != 2 + size * (item["gap"] + 1):
        raise ValueError("Truncated turn fixture")
    frames = [memoryview(raw)[p:p+size] for p in range(2, len(raw), size)]
    a, b, *targets = turns.orient(frames, height * 16 // 9, ORIENTATIONS[item["orientation"]])
    record = dict(id=item["id"], height=height, source_sha256=turns.digest(raw),
                  packet=turns.digest(a, b, *targets))
    return record, a, b, targets


def estimate(pipe, a, b, gap):
    pipe.stdin.write(bytes([gap]))
    pipe.stdin.write(a)
    pipe.stdin.write(b)
    pipe.stdin.flush()
    expected = len(a) * (gap - 1)
    image = pipe.stdout.read(expected)
    if len(image) != expected:
        raise ValueError("Incomplete generated picture")
    return image


def check_delta(pipe, height, item, truth, before, after):
    # Regions and reference pictures are withheld until both arms complete.
    size = turns.size(height)
    if (len(truth) != item["gap"] - 1 or any(len(t) != size for t in truth) or
            len(before) != len(after) or len(before) != len(truth) * size):
        raise ValueError("Unexpected comparison shape")
    if before == after:
        return
    pipe.stdin.write(bytes(item[k] for k in ("id", "gap", "seed", "layer", "orientation")))
    for data in [before, after, *truth]:
        pipe.stdin.write(data)
    pipe.stdin.flush()
    for phase in range(1, item["gap"]):
        for zone in range(4):
            line = pipe.stdout.readline().split()
            row = dict(zip(FIELDS, map(int, line), strict=True))
            if list(row.values())[:6] != [height, item["id"], item["layer"], item["gap"], phase, zone]:
                raise ValueError("Wrong score identity")
            if (row["severe"] != row["added"] - row["fixed"] or
                    row["edges"] != row["internal"] + row["boundary"] or
                    row["gradient"] != row["inside"] + row["cross"]):
                raise ValueError("Inconsistent gradient or severity partition")
            yield row


def replay(height, arms, output):
    turns.size(height)
    manifest, results = [], []
    with tempfile.TemporaryDirectory() as tmp, ExitStack() as stack:
        work = Path(tmp)
        renderer = turns.build(height, work)
        children = []
        if arms is not None:
            compiler = turns.HERE.parent / "device/reference.sh"
            flags = [compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror", f"-DRESIDENT_HEIGHT={height}"]
            for index, source in enumerate([*arms, None]):
                program = work / f"child-{index}"
                units = ["-I", source.resolve(), HERE / "challenge_pair.cpp"] if source else [HERE / "challenge_score.cpp"]
                subprocess.run([*flags, *units, "-o", program], check=True)
                task = subprocess.Popen([program], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
                children.append(stack.enter_context(task))
        for item in layout():
            record, a, b, truth = render(renderer, height, item)
            manifest.append(record)
            if arms is not None:
                before, after = (estimate(p, a, b, item["gap"]) for p in children[:2])
                results.extend(check_delta(children[2], height, item, truth, before, after))
        for p in children:
            p.stdin.close()
            if p.stdout.read() or p.wait():
                raise RuntimeError(f"Bad process status for {p.args}")
    if digest(manifest) != PACKETS[height]:
        raise ValueError("Unexpected packet digests")
    output.mkdir()
    (output / "packets.json").write_text(json.dumps(manifest, indent=2) + "\n")
    print(height, len(manifest), PACKETS[height])
    if arms is not None:
        with (output / "changes.csv").open("x", newline="") as f:
            w = csv.DictWriter(f, fieldnames=FIELDS)
            w.writeheader()
            w.writerows(results)
        for zone, label in enumerate(("all", "moving object", "stationary strip", "background")):
            # A changed neighbor or previous phase can affect a region that
            # has no direct RGB changes. Include those gradient/temporal terms.
            group = [r for r in results if r["zone"] == zone]
            print(label, "phases", sum(r["changed"] > 0 for r in group),
                  *(f"{k}={sum(r[k] for r in group)}" for k in FIELDS[7:]))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("height", type=int, choices=turns.HEIGHTS)
    parser.add_argument("output", type=Path, help="new output directory")
    parser.add_argument("--compare", nargs=2, type=Path, metavar=("OLD_ADAPTIVE", "NEW_ADAPTIVE"))
    opts = parser.parse_args()
    replay(opts.height, opts.compare, opts.output)
