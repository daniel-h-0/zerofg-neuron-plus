"""Score a single prediction against both possible edit times."""

import argparse
import csv
import json
from pathlib import Path
import subprocess
import zlib

import replay
import splices
import station


FIELDS = "id slot role gap stride hidden output cut crc_truth sha_pred".split()


def load(cache, key):
    data = {}
    for camera in splices.CAMERAS:
        frames = station.frames(camera, cache, key)
        data.update({(camera, i): frame for i, frame in enumerate(frames)})
    return data


def rows(packets, generator, scorer, images, labels, overlays):
    for row in packets:
        a, b = tuple(row["left"]), tuple(row["right"])
        gap = row["gap"]
        # The prediction pipe does not receive either truth or the role.
        item = dict(id=row["id"], slot=row["slot"], gap=gap, elapsed_ns=row["elapsed_ns"],
                    left=a, right=b, targets=range(1, gap), rgbas=row["endpoints"])
        state, generated = replay.predict(generator, item, {a: images[a], b: images[b]})
        cut = int(bool(int(state["flags"]) & 8))
        nearest = [images[a if 2*k <= gap else b] for k in range(1, gap)]
        if cut and generated != nearest:
            raise ValueError("Cut did not repeat the expected endpoints")
        predictions = {"worker": generated}
        edited = row["role"] == "edit"
        if edited:
            predictions["nearest"] = nearest
        for kind, outputs in predictions.items():
            hashes = [station.sha(frame) for frame in outputs]
            for policy in (("early", "late") if edited else ("continuous",)):
                key = "early" if policy == "continuous" else policy
                scores = dict(item, targets=[tuple(f) for f in row[key]])
                replay.measure(scorer, scores, outputs, images, labels, overlays)
                for phase, target in enumerate(scores["targets"], 1):
                    crc = f"{zlib.crc32(images[target]):08x}"
                    if row[key + "_hashes"][phase-1]["crc"] != crc:
                        raise ValueError("Wrong hidden target")
                    total = 0
                    for zone, label in enumerate(replay.LABELS):
                        result = replay.read(scorer, replay.METRICS)
                        if (int(result["phase"]), int(result["zone"])) != (phase, zone):
                            raise ValueError("Wrong score index")
                        if zone == 0 and int(result["pixels"]) != station.PIXELS:
                            raise ValueError("Incomplete image")
                        if zone == 1 or zone >= 4:
                            total += int(result["pixels"])
                        result["zone"] = label
                        yield dict(
                            id=row["id"], slot=row["slot"], role=row["role"], gap=gap, stride=row["stride"],
                            hidden=policy, output=kind, cut=cut, crc_truth=crc, sha_pred=hashes[phase-1],
                            **state, **result,
                        )
                    if total != station.PIXELS:
                        raise ValueError("Incomplete region partition")


def run(cache, manifest, output, tools):
    raw = manifest.read_bytes()
    if station.sha(raw) != splices.PACKETS:
        raise ValueError("Unexpected Station splice manifest")
    packets = json.loads(raw)
    layers = [load(cache, key) for key in ("truth.rgba", "id.bin", "coverage.r8")]

    def launch(name):
        return subprocess.Popen([tools / name], stdin=subprocess.PIPE, stdout=subprocess.PIPE)

    with output.open("x", newline="") as stream, launch("generate") as gen, launch("measure") as score:
        table = csv.DictWriter(stream, fieldnames=FIELDS + replay.STATE + replay.METRICS)
        table.writeheader()
        counts = {}
        cuts = set()
        for row in rows(packets, gen, score, *layers):
            table.writerow(row)
            if row["zone"] == "all":
                key = row["role"], row["hidden"], row["output"]
                counts[key] = counts.get(key, 0) + 1
                if row["cut"]:
                    cuts.add((row["id"], row["role"]))
        for child in (gen, score):
            child.stdin.close()
            if child.stdout.read() or child.wait():
                raise RuntimeError(f"Failed process {child.args}")
        if sorted(counts.values()) != [144] * 6:
            raise ValueError("Incomplete splice replay")
    for role in ("before", "edit", "after"):
        print(role, sum(r == role for _, r in cuts), "decisions out of 72")
    print(station.sha(output.read_bytes()), output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cache", type=Path)
    parser.add_argument("manifest", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--tools", type=Path, default=Path.cwd(), help="location of generate and measure")
    opts = parser.parse_args()
    run(opts.cache, opts.manifest, opts.output, opts.tools.resolve())
