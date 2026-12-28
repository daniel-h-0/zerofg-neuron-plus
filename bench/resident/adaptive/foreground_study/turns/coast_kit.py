"""Rebuild the measured endpoint sequence and both offline references."""
import argparse
import gzip
import hashlib
import json
from pathlib import Path

import coast
import coast_summary


CLEAR = "460a9caedc2956d396121a9da6e3bca6c3bc072ca660c6c59824ca7f75e037b5"
EXPECTED = {
    "unclocked": "855d436320849ab35c186afcf75c41ad0d05aef8efa93df142c84106696fffa6",
    "clocked": "a1b2ac3e8b15c7f1fd438e42199bd2263ddc03c5e83a5594ac6567a0dcce6535",
}


def stream(dest, images):
    dest.write(b"AGF1" + bytes([3]))
    for gap in (2, 3, 4):
        dest.write(bytes([120//gap, gap, 24//gap]))
        for tick in range(0, 25, gap):
            dest.write(images[tick])


def metadata(records, images, height, clock):
    data = {}
    source = coast.PINS["clear"][(720, 1080).index(height)]
    for item in coast.pairs():
        key, gap, slot = (item[k] for k in ("pair", "gap", "slot"))
        first, last = item["left"], item["right"]
        endpoints = hashlib.sha256(images[first])
        endpoints.update(images[last])
        values = []
        for k in range(1, gap):
            row = records["clear", height, clock, key, k]
            if (any(row[name] != str(v) for name, v in item.items()) or
                    (row["crc_a"], row["crc_b"], row["crc_truth"]) != tuple(
                        coast.crc(images[tick]) for tick in (first, last, first+k))):
                raise ValueError("Wrong source or hidden target")
            if int(row["flags"]) & 8:
                raise ValueError("Unexpected edit on continuous control")
            values.append(row["crc_pred"])
        data[key] = dict(clip="coast-120", seed=195, start=slot, gap=gap,
                         fps=item["fps"], continued=bool(slot),
                         input=dict(kind="coast", tick=first, source_sha256=source),
                         endpoints_sha256=endpoints.hexdigest(),
                         prior=values, candidate=values, candidate_cut=0, prior_cut=0)
    return data


def pack(tools, scores, output):
    if coast.sha(scores.read_bytes()) != CLEAR:
        raise ValueError("Expected the recorded clear.csv baseline")
    rows = coast_summary.read([scores])
    groups = {name: {} for name in EXPECTED}
    output.mkdir()
    for height in (720, 1080):
        images = coast.frames(tools / f"coast-{height}", height, "clear")
        with (output / f"{height}.gz").open("xb") as raw:
            with gzip.GzipFile(filename="", fileobj=raw, mode="wb", mtime=0, compresslevel=1) as dst:
                stream(dst, images)
        for clock, group in enumerate(groups.values()):
            group[str(height)] = metadata(rows, images, height, clock)
        del images
    for name, group in groups.items():
        blob = (json.dumps(group, indent=2) + "\n").encode()
        if coast.sha(blob) != EXPECTED[name]:
            raise ValueError("Control data changed")
        (output / f"{name}.json").write_bytes(blob)
        print(name, EXPECTED[name])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("tools", type=Path)
    parser.add_argument("scores", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    pack(args.tools.resolve(), args.scores, args.output)
