"""Rebuild the five offline OpenMW comparisons from the checked-in RGB crops."""
import argparse
import hashlib
import json
from pathlib import Path
import sys

import numpy as np
from PIL import Image

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[2] / "examples"))
import inspect_midpoints as viewer


def load_image(record, width, height):
    path = HERE / record["file"]
    if viewer.digest(path) != record["sha256"]:
        raise ValueError(f"PNG checksum mismatch for {path.name}")
    with Image.open(path) as image:
        if image.mode != "RGB" or image.size != (width, height):
            raise ValueError(f"Wrong format for {path.name}")
        if hashlib.sha256(image.tobytes()).hexdigest() != record["rgb_sha256"]:
            raise ValueError(f"RGB checksum mismatch for {path.name}")
        return np.asarray(image.convert("RGBA"))


def example(case):
    x, y, w, h = case["region"]
    if x % 32 or y % 32 or not (0 <= x <= 1280-w and 0 <= y <= 720-h):
        raise ValueError("Region outside frame or off grid")
    images = [load_image(case["images"][key], w, h)
              for key in ("a", "ref", "b", "before", "after")]
    n, mode = case["target"], case["mode"]
    title = f"{case['scene'].title()} · {n} · {mode-1} → {mode}"
    note = f"Real {n-1} and {n+1} · hidden {n} · desktop a2a99672"
    item = viewer.item(title, note, mode, np.stack(images[:3]), *images[3:])
    if item["stats"] != case["region_stats"] or item["points"] != case["points"]:
        raise ValueError(f"Comparison has changed for {title}")
    item["region"] = [x, y]
    return item


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, help="new self-contained HTML file")
    args = parser.parse_args()
    data = json.loads((HERE / "measurements.json").read_text(encoding="utf-8"))
    if viewer.digest(HERE / "pairs.csv") != data["pairs_sha256"]:
        raise ValueError("Unexpected full-frame scores")
    viewer.save(args.output, [example(case) for case in data["examples"]])


if __name__ == "__main__":
    main()
