"""Compare released native turbine motion at original scale, omitting the bars."""

import argparse
import csv
import json
from pathlib import Path
import struct
import subprocess
import zlib

import numpy as np
import turbine as t


STATE = ("flags valid continuous guide twist shape accelerated depth reliable ratio relative "
         "crc_a crc_b p0 p1 p2 p3 p4 p5 p6 p7").split()
METRICS = "outside modified_alpha rgb severe temporal flicker gradient edges".split()
FIELDS = "id camera take stride gap slot left right phase crc_pred crc_truth sha_pred".split()
SIZE = t.CANVAS * t.LINES * 4
TOP, LEFT = (t.LINES - t.H) // 2, (t.CANVAS - t.W) // 2


def predict(proc, item, left, right):
    proc.stdin.write(struct.pack("<III", item["slot"], item["gap"], item["elapsed_ns"]))
    if not item["slot"]:
        proc.stdin.write(left)
    proc.stdin.write(right)
    proc.stdin.flush()
    fields = proc.stdout.readline().decode("ascii").strip().split(",")
    state = dict(zip(STATE, fields, strict=True))
    if [state["crc_a"], state["crc_b"]] != [record["crc"] for record in item["rgbas"][:2]]:
        raise ValueError("Unexpected endpoint CRC")
    frames = [proc.stdout.read(SIZE) for _ in range(1, item["gap"])]
    if any(len(p) != SIZE for p in frames):
        raise ValueError("Truncated output")
    if int(state["flags"]) & 8:
        for k, p in enumerate(frames, 1):
            if p != (left if 2*k <= item["gap"] else right):
                raise ValueError("Unexpected endpoint selection")
    return state, frames


def stats(d):
    diff = np.abs(d)
    return int(diff.sum()), int(np.any(diff >= 64, axis=2).sum())


def view(image):
    return np.frombuffer(image, dtype=np.uint8).reshape(t.LINES, t.CANVAS, 4)


def measure(outputs, targets):
    previous = None
    for i, (estimate, truth) in enumerate(zip(outputs, targets, strict=True)):
        frame, ref = view(estimate), view(truth)
        changed = np.any(frame != ref, axis=2)
        inside = np.s_[TOP:TOP+t.H, LEFT:LEFT+t.W]
        outside = int(changed.sum() - changed[inside].sum())
        alpha = int((frame[inside][:, :, 3] != ref[inside][:, :, 3]).sum())
        delta = frame[inside][:, :, :3].astype(np.int16) - ref[inside][:, :, :3]
        rgb, severe = stats(delta)
        temporal, flicker = ((rgb, severe) if previous is None else stats(delta - previous))
        if i + 1 == len(outputs):
            temporal += rgb
            flicker += severe
        horizontal = stats(delta[:, 1:] - delta[:, :-1])
        vertical = stats(delta[1:] - delta[:-1])
        gradient, edges = [x+y for x, y in zip(horizontal, vertical)]
        previous = delta
        yield dict(zip(METRICS, (outside, alpha, rgb, severe, temporal, flicker, gradient, edges), strict=True))


def run(cache, manifest, output, executable):
    if manifest.read_bytes() != t.encoded(t.packets(cache)):
        raise ValueError("Inconsistent turbine packets")
    packets = json.loads(manifest.read_bytes())
    n = 0
    with output.open("x", newline="") as out, \
            subprocess.Popen([executable], stdin=subprocess.PIPE, stdout=subprocess.PIPE) as pipe:
        table = csv.DictWriter(out, fieldnames=FIELDS + STATE + METRICS)
        table.writeheader()
        for camera in t.CAMERAS:
            for take in t.PASSES:
                images = t.frames(cache, camera, take)
                for row in packets:
                    if (row["camera"], row["take"]) != (camera, take):
                        continue
                    a, b = row["left"], row["right"]
                    state, outputs = predict(pipe, row, images[a], images[b])
                    targets = [images[x] for x in row["targets"]]
                    for phase, score in enumerate(measure(outputs, targets), 1):
                        values = {k: row[k] for k in FIELDS[:8]}
                        pred = outputs[phase-1]
                        table.writerow(dict(
                            **values, phase=phase, crc_pred=f"{zlib.crc32(pred):08x}",
                            crc_truth=row["rgbas"][phase+1]["crc"], sha_pred=t.sha(pred),
                            **state, **score,
                        ))
                        n += 1
                print(camera, take, n, flush=True)
                del images
        pipe.stdin.close()
        if pipe.stdout.read() or pipe.wait():
            raise RuntimeError("Turbine generator failed")
    if n != 384:
        raise ValueError("Missing turbine outputs")
    print(t.sha(output.read_bytes()), output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cache", type=Path)
    parser.add_argument("manifest", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--executable", type=Path, required=True)
    opts = parser.parse_args()
    run(opts.cache, opts.manifest, opts.output, opts.executable.resolve())
