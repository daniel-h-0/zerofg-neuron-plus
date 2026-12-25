"""Rebuild a folder's offline OpenMW comparisons from its checked-in RGB crops.

Run changes/pack.py or substep/pack.py."""
import argparse
import hashlib
import json
from pathlib import Path
import sys

import numpy as np
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "examples"))
import inspect_midpoints as viewer


def load_image(folder, record, width, height):
    path = folder / record["file"]
    if viewer.digest(path) != record["sha256"]:
        raise ValueError(f"PNG checksum mismatch for {path.name}")
    with Image.open(path) as image:
        if image.mode != "RGB" or image.size != (width, height):
            raise ValueError(f"Wrong format for {path.name}")
        if hashlib.sha256(image.tobytes()).hexdigest() != record["rgb_sha256"]:
            raise ValueError(f"RGB checksum mismatch for {path.name}")
        return np.asarray(image.convert("RGBA"))


def example(folder, case, source):
    x, y, w, h = case["region"]
    if x % 32 or y % 32 or not (0 <= x <= 1280-w and 0 <= y <= 720-h):
        raise ValueError("Region outside frame or off grid")
    images = [load_image(folder, case["images"][key], w, h)
              for key in ("a", "ref", "b", "before", "after")]
    n, mode = case["target"], case["mode"]
    title = f"{case['scene'].title()} · {n} · {mode-1} → {mode}"
    note = f"Real {n-1} and {n+1} · hidden {n} · desktop {source[:8]}"
    item = viewer.item(title, note, mode, np.stack(images[:3]), *images[3:])
    if item["stats"] != case["region_stats"] or item["points"] != case["points"]:
        raise ValueError(f"Comparison has changed for {title}")
    item["region"] = [x, y]
    return item


def main(folder):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("output", type=Path, help="new self-contained HTML file")
    args = parser.parse_args()
    data = json.loads((folder / "measurements.json").read_text(encoding="utf-8"))
    if viewer.digest(folder / "pairs.csv") != data["pairs_sha256"]:
        raise ValueError("Unexpected full-frame scores")
    viewer.save(args.output, [example(folder, case, data["renderer"]["source"]) for case in data["examples"]])
