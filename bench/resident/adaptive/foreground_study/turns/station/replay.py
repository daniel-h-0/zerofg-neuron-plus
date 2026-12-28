"""Replay a single native Station packet manifest. Scores never enter the solver."""
import argparse
import csv
import json
from pathlib import Path
import struct
import subprocess
import zlib

import station


STATE = ("flags valid continuous guide twist shape accelerated depth reliable ratio relative "
         "crc_a crc_b p0 p1 p2 p3 p4 p5 p6 p7").split()
METRICS = "phase zone pixels rgb severe temporal flicker gradient edges".split()
LABELS = "all hud new_hud vacated vehicle wire foliage led world".split()
FIELDS = "id camera stride gap slot left right edit time_ns crc_pred crc_truth sha_pred".split()


def read(pipe, names):
    line = pipe.stdout.readline().decode("ascii").strip().split(",")
    return dict(zip(names, line, strict=True))


def predict(pipe, item, images):
    a, b = item["left"], item["right"]
    pipe.stdin.write(struct.pack("<III", item["slot"], item["gap"], item["elapsed_ns"]))
    if not item["slot"]:
        pipe.stdin.write(images[a])
    pipe.stdin.write(images[b])
    pipe.stdin.flush()
    state = read(pipe, STATE)
    if [state["crc_a"], state["crc_b"]] != [q["crc"] for q in item["rgbas"][:2]]:
        raise ValueError(f"Endpoint mismatch at pair {item['id']}")
    outputs = [pipe.stdout.read(4 * station.PIXELS) for _ in item["targets"]]
    if any(len(frame) != 4 * station.PIXELS for frame in outputs):
        raise ValueError(f"Truncated output at pair {item['id']}")
    return state, outputs


def measure(pipe, item, outputs, images, labels, overlays):
    pipe.stdin.write(bytes([item["gap"]]))
    for t in (item["left"], item["right"]):
        pipe.stdin.write(overlays[t])
    for t, output in zip(item["targets"], outputs, strict=True):
        for field in (output, images[t], labels[t], overlays[t]):
            pipe.stdin.write(field)
    pipe.stdin.flush()


def rows(generator, scorer, camera, cache, packets):
    images = station.frames(camera, cache)
    labels = station.frames(camera, cache, "id.bin")
    overlays = station.frames(camera, cache, "coverage.r8")
    for item in packets:
        if item["camera"] != camera:
            continue
        state, outputs = predict(generator, item, images)
        measure(scorer, item, outputs, images, labels, overlays)
        for phase, output in enumerate(outputs, 1):
            common = {k: item[k] for k in FIELDS[:7]}
            common.update(edit=int(item["change"]), time_ns=item["elapsed_ns"],
                          crc_pred=f"{zlib.crc32(output):08x}", crc_truth=item["rgbas"][1+phase]["crc"],
                          sha_pred=station.sha(output))
            total = 0
            for index, label in enumerate(LABELS):
                result = read(scorer, METRICS)
                if (int(result["phase"]), int(result["zone"])) != (phase, index):
                    raise ValueError(f"Wrong score index at pair {item['id']}")
                if index == 0 and int(result["pixels"]) != station.PIXELS:
                    raise ValueError("Truncated whole-frame score")
                if index == 1 or index >= 4:
                    total += int(result["pixels"])
                result["zone"] = label
                yield {**common, **state, **result}
            if total != station.PIXELS:
                raise ValueError(f"Incomplete region partition at pair {item['id']}")


def run(cache, manifest, output, tools):
    data = manifest.read_bytes()
    if station.sha(data) != station.PACKETS:
        raise ValueError("Wrong Station packet manifest")
    packets = json.loads(data)

    def launch(name):
        return subprocess.Popen([tools / name], stdin=subprocess.PIPE, stdout=subprocess.PIPE)

    count = 0
    with output.open("x", newline="") as stream, launch("generate") as gen, launch("measure") as score:
        table = csv.DictWriter(stream, fieldnames=FIELDS + STATE + METRICS)
        table.writeheader()
        for camera in station.CAMERAS:
            for row in rows(gen, score, camera, cache, packets):
                table.writerow(row)
                count += row["zone"] == "all"
            print(camera, count, flush=True)
        for child in (gen, score):
            child.stdin.close()
            if child.stdout.read() or child.wait() != 0:
                raise RuntimeError(f"Failed Station process {child.args}")
    if count != 384:
        raise ValueError(f"Incomplete replay, got {count} phases")
    print(station.sha(output.read_bytes()), output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cache", type=Path)
    parser.add_argument("manifest", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--tools", type=Path, default=Path.cwd(), help="location of generate and measure")
    args = parser.parse_args()
    run(args.cache, args.manifest, args.output, args.tools.resolve())
