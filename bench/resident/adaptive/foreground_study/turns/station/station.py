"""Freeze the native Station schedule for host comparisons across FG implementations."""

import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import zlib

CAMERAS = ("still", "pan", "walk", "turn", "brake", "cut")
FRAMES = 24
PIXELS = 1920 * 1080
SCHEDULE = "36018b50ab7c53a7ccd7200ff9ef161494ebf44179fea26b4b5a467a94db4ddd"
PACKETS = "fc730210d8d68b4983eb01ca8fc0d42778cee9b9c317a4870d564b26584c9257"
SOURCES = json.loads(Path(__file__).with_name("sources.json").read_text())


def sha(data):
    return hashlib.sha256(data).hexdigest()


def layout():
    """Only slot zero resets the consumer, including before a genuine edit."""
    rows = []
    for camera in CAMERAS:
        for stride in (1, 2, 4):
            for gap in (2, 3, 4):
                step = stride * gap
                for slot, left in enumerate(range(0, FRAMES - step, step)):
                    right = left + step
                    rows.append(dict(
                        id=len(rows), camera=camera, stride=stride, gap=gap, slot=slot,
                        left=left, right=right, change=camera == "cut" and left < 12 <= right,
                        targets=list(range(left + stride, right, stride)),
                        elapsed_ns=(step * 1_000_000_000 + 15) // 30,
                    ))
    return rows


def frames(camera, cache, key="truth.rgba"):
    """Check the decoded native sequence, allowing equivalent lossless compression."""
    if camera not in CAMERAS or key not in ("truth.rgba", "id.bin", "coverage.r8"):
        raise ValueError((camera, key))
    path = Path(cache) / ("station-" + camera) / (key + ".zst")
    size = PIXELS * (4 if key == "truth.rgba" else 1)
    data = subprocess.check_output(["zstd", "--single-thread", "-qdc", "--", path])
    if len(data) != FRAMES * size or sha(data) != SOURCES[camera][key]:
        raise ValueError(f"Unexpected decoded Station input in {path}")
    view = memoryview(data)
    return [view[i:i+size] for i in range(0, len(data), size)]


def packets(cache):
    records = []
    for camera in CAMERAS:
        rgba = frames(camera, cache)
        digests = [dict(sha256=sha(frame), crc=f"{zlib.crc32(frame):08x}") for frame in rgba]
        for item in layout():
            if item["camera"] != camera:
                continue
            a, b = item["left"], item["right"]
            both = hashlib.sha256(rgba[a])
            both.update(rgba[b])
            records.append(dict(
                **item, endpoints_sha256=both.hexdigest(),
                rgbas=[digests[i] for i in (a, b, *item["targets"])],
            ))
        del rgba
    return records


def encoded(rows, expected):
    data = (json.dumps(rows, indent=2) + "\n").encode()
    if sha(data) != expected:
        raise ValueError(f"Expected {expected} but got {sha(data)}")
    return data


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cache", type=Path, help="folder containing station-{camera} directories")
    parser.add_argument("output", type=Path, help="new directory for the two manifests")
    args = parser.parse_args()
    schedule = encoded(layout(), SCHEDULE)
    data = encoded(packets(args.cache), PACKETS)
    args.output.mkdir()
    (args.output / "schedule.json").write_bytes(schedule)
    (args.output / "packets.json").write_bytes(data)
    print("Verified 54 histories, 222 pairs and 384 targets", PACKETS)


if __name__ == "__main__":
    main()
