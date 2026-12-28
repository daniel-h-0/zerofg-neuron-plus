"""Native and reference Cycles motion centered in a fixed 720p worker canvas."""

import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import zlib


W, H = 1152, 648
CANVAS, LINES = 1280, 720
COUNT = 24
CAMERAS = ("pan", "walk", "still")
PASSES = ("native", "reference")
SOURCES = {
    "pan": {
        "native": "89f2177d230c34fd25dc0c59e1c14999568e0b42a7b30c2533f30d3fd35e438d",
        "reference": "e14d218f8541c4b8a7373dd605bef159ef256fbe452442e3305cb260eaf15824",
    },
    "walk": {
        "native": "e00218be6c19fb3c8d72e31e52add14ff75aa84eb631911c4d3a20dcbd809edc",
        "reference": "53749ff2d6fea6a866d75ab32a6f260ce518683ed48c164ce40991c5f6c075cc",
    },
    "still": {
        "native": "973f6692fec76a739625b303349c3df0f30f7da88aa316f7fb576fa9a5d169a7",
        "reference": "750a19bc217cec3acbcc1f32c91482b36d298ed16ea5f60f1e0201df4776a9cf",
    },
}


def sha(data):
    return hashlib.sha256(data).hexdigest()


def layout():
    rows = []
    for camera in CAMERAS:
        for take in PASSES:
            for stride in (1, 2, 4):
                for gap in (2, 3, 4):
                    step = gap * stride
                    for slot, a in enumerate(range(0, COUNT - step, step)):
                        rows.append(dict(
                            id=len(rows), camera=camera, take=take, stride=stride, gap=gap, slot=slot,
                            left=a, right=a + step, targets=list(range(a + stride, a + step, stride)),
                            elapsed_ns=(step * 1_000_000_000 + 15) // 30,
                        ))
    return rows


def center(frame):
    if len(frame) != W * H * 4:
        raise ValueError("Expected one complete RGBA8 frame")
    black = b"\x00\x00\x00\xff"
    out = bytearray(black * (CANVAS * LINES))
    src = memoryview(frame)
    for y in range(H):
        at = ((y + (LINES-H)//2)*CANVAS + (CANVAS-W)//2) * 4
        out[at:at+4*W] = src[y*W*4:(y+1)*W*4]
    return bytes(out)


def frames(cache, camera, take):
    if camera not in CAMERAS or take not in PASSES:
        raise ValueError("Unknown camera or rendering pass")
    path = Path(cache) / ("turbine-" + camera) / take / "truth.rgba.zst"
    raw = subprocess.check_output(["zstd", "-qdc", "--single-thread", "--", path])
    size = 4 * W * H
    if len(raw) != COUNT * size or sha(raw) != SOURCES[camera][take]:
        raise ValueError(f"Wrong decoded source for {camera} {take}")
    view = memoryview(raw)
    return [center(view[i:i+size]) for i in range(0, len(raw), size)]


def packets(cache):
    table = []
    for camera in CAMERAS:
        for take in PASSES:
            data = frames(cache, camera, take)
            records = [dict(sha256=sha(frame), crc=f"{zlib.crc32(frame):08x}") for frame in data]
            for row in layout():
                if (row["camera"], row["take"]) != (camera, take):
                    continue
                order = (row["left"], row["right"], *row["targets"])
                table.append(dict(**row, rgbas=[records[i] for i in order]))
            del data
    return table


def encoded(rows):
    return (json.dumps(rows, indent=2) + "\n").encode()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cache", type=Path, help="directory containing turbine-{pan,walk,still}")
    parser.add_argument("output", type=Path, help="new directory")
    args = parser.parse_args()
    manifest = encoded(packets(args.cache))
    args.output.mkdir()
    (args.output / "packets.json").write_bytes(manifest)
    print("packet SHA-256", sha(manifest))
