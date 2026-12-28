#!/usr/bin/env python3
"""Run matched consecutive-frame comparisons on local RGBA8 recordings. No device."""
import argparse
import csv
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
COLUMNS = ("clip,height,gap,start,phase,before_flags,after_flags,arm,zone,pixels,changed,"
           "e0,e1,q0,q1,severe0,severe1,fixed,added,best_tile,worst_tile,x,y")

TRACE = ("clip,tree,height,gap,start,x,y,gradient,component,mask,projected,vote,ordinary,"
         "fg_x16,fg_y16,ax,ay,bx,by,local_x,local_y,still,fg_ab,fg_ba,camera_ab,camera_ba,"
         "corner_ab,corner_ba,local_ab,local_ba,overlay,rejected,paint_only,exposure,"
         "overlay_region,other_x,other_y,other_ab,other_ba")

TILES = "clip,height,gap,start,phase,arm,x,y,pixels,changed,delta,fixed,added"


def build(before: Path, after: Path, height: int, out: Path, policy=None) -> Path:
    common = [os.environ.get("CXX", "c++"), "-std=c++17", "-O3", "-Wall", "-Wextra",
              "-Werror", f"-DRESIDENT_HEIGHT={height}"]
    objects = []
    for name, root in [("before", before), ("after", after)]:
        obj = out / f"{name}-{height}.o"
        flags = [f"-DSTUDY_{policy.upper()}"] if name == "after" and policy else []
        subprocess.run([*common, *flags, f"-Dzr={name}_zr", f"-DARM={name}", "-I", root,
                        "-c", HERE / "worker.cpp", "-o", obj], check=True)
        objects.append(obj)
    exe = out / f"score-{height}"
    subprocess.run([*common, HERE / "score.cpp", *objects, "-o", exe], check=True)
    return exe


def verified(root: Path, row: dict, key: str, length: int) -> Path:
    path = root / row[key]
    if path.stat().st_size != length:
        raise ValueError(f"unexpected length for {path}")
    with path.open("rb") as stream:
        if hashlib.file_digest(stream, "sha256").hexdigest() != row[f"{key}_sha256"]:
            raise ValueError(f"hash mismatch for {path}")
    return path


def resize(src: Path, dst: Path, frames: int, height: int, target: int) -> None:
    from PIL import Image
    width = height * 16 // 9
    with src.open("rb") as f, dst.open("wb") as g:
        for _ in range(frames):
            raw = f.read(width * height * 4)
            rgb = Image.frombytes("RGB", (width, height), raw, "raw", "RGBX")
            image = rgb.resize((target * 16 // 9, target), Image.Resampling.LANCZOS)
            g.write(image.tobytes("raw", "RGBX"))


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path, help="baseline adaptive source directory")
    parser.add_argument("manifest", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--candidate", type=Path, help="defaults to this adaptive source directory")
    parser.add_argument("--root", type=Path, help="directory containing manifest inputs")
    parser.add_argument("--gap", type=int, choices=(2, 3, 4), nargs="+", default=[2, 3, 4])
    parser.add_argument("--mode", type=int, choices=(69, 70, 71), default=70)
    parser.add_argument("--consumers", choices=("reference", "candidate"),
                        help="also isolate projection masking, repaint and sway on one mode 70 tree")
    parser.add_argument("--policy", choices=("layers", "strokes"),
                        help="compare public mode 71 or the balanced static stroke selector to mode 70 in one tree")
    parser.add_argument("--cross", action="store_true", help="resize each clip to the other resident size")
    parser.add_argument("--landings", type=Path, help="write per-cell bidirectional evidence to a separate CSV")
    parser.add_argument("--tiles", type=Path, help="write errors for every changed tile")
    parser.add_argument("--clip", nargs="+", help="restrict the run to these manifest entries")
    args = parser.parse_args()
    if args.consumers and args.mode != 70:
        parser.error("consumer comparisons require mode 70")
    if args.policy:
        if args.consumers or args.mode != 70 or args.candidate or args.landings:
            parser.error("use one reference tree, mode 70 and no landings for policy comparisons")
        if args.policy == "strokes" and args.gap != [2]:
            parser.error("the balanced selector requires --gap 2 and 1080p")
        args.candidate = args.reference
    if not args.candidate:
        args.candidate = HERE.parent
    outputs = [path.resolve() for path in (args.output, args.landings, args.tiles) if path]
    if any(path.exists() or not path.parent.is_dir() for path in outputs):
        parser.error("choose new output files")
    if len(outputs) != len(set(outputs)):
        parser.error("each output needs a distinct file")
    for root in (args.reference, args.candidate):
        if not (root / "pipeline.h").is_file():
            parser.error(f"missing resident adaptive source in {root}")
    cases = json.loads(args.manifest.read_text())
    if not cases or not isinstance(cases, dict) or len(set(args.gap)) != len(args.gap):
        parser.error("provide named clips and distinct gaps")
    if args.clip:
        if set(args.clip) - cases.keys():
            parser.error("unknown clip")
        cases = {k: v for k, v in cases.items() if k in args.clip}
    root = args.root or args.manifest.parent
    with tempfile.TemporaryDirectory(prefix="resident-score-") as temp:
        folder = Path(temp)
        programs = {}
        table, trace = folder / "scores.csv", folder / "landings.csv"
        tiles = folder / "tiles.csv"
        if args.landings:
            trace.write_text(TRACE + "\n")
        if args.tiles:
            tiles.write_text(TILES + "\n")
        with table.open("x") as log:
            print(COLUMNS, file=log, flush=True)
            for name, row in cases.items():
                if not re.fullmatch(r"[A-Za-z0-9_][a-zA-Z0-9_.-]*", name):
                    raise ValueError("invalid clip name")
                height, count = row["height"], row["frames"]
                if (type(height) is not int or height not in (720, 1080) or
                        type(count) is not int or count <= max(args.gap)):
                    raise ValueError(f"invalid dimensions or frame count for {name}")
                pixels = height * (height * 16 // 9) * count
                path = verified(root, row, "rgba", pixels * 4)
                labels = "-"
                if args.cross:
                    new = folder / "converted.rgba"
                    resize(path, new, count, height, 1800 - height)
                    height, path = 1800 - height, new
                elif "labels" in row:
                    labels = verified(root, row, "labels", pixels)
                if args.policy == "strokes" and height != 1080:
                    parser.error("the balanced selector requires 1080p")
                if height not in programs:
                    programs[height] = build(args.reference, args.candidate, height, folder, args.policy)
                for gap in args.gap:
                    command = [programs[height], name, str(count), str(gap), str(args.mode), path, labels]
                    command.extend((trace if args.landings else "-", tiles if args.tiles else "-"))
                    if args.consumers or args.policy:
                        command.append(args.consumers or args.policy)
                    subprocess.run(command, check=True, stdout=log)
                if args.cross:
                    path.unlink()
        # An interrupted run must not look like a complete result.
        expected = sum((row["frames"] - 1) // gap * (gap - 1)
                       for row in cases.values() for gap in args.gap)
        with table.open() as log:
            rows = sum(row["arm"] == "candidate" and row["zone"] == "-1"
                       for row in csv.DictReader(log))
        if rows != expected:
            raise RuntimeError(f"expected {expected} scored targets, got {rows}")
        for src, dest in ((trace, args.landings), (tiles, args.tiles), (table, args.output)):
            if dest:
                with src.open("rb") as f, dest.open("xb") as g:
                    shutil.copyfileobj(f, g)


if __name__ == "__main__":
    main()
