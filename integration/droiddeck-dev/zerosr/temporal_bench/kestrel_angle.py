"""Capture oblique motion and the three resolutions of the Kestrel scale head.

Use the same training-only tile split as kestrel_probe. The first four
sheets are detailed. Two others cover less structured material. The
motion probe runs without the network and never reads validation data.
"""

import argparse
import json
from pathlib import Path

import numpy as np

import kestrel_clock as clock
import kestrel_core as core
import kestrel_display as display
import kestrel_layout as layout
import kestrel_probe as probe

RECORD = Path(__file__).with_suffix(".json")
WIDE = RECORD.with_name("kestrel_scale.json")
BAND = RECORD.with_name("kestrel_band.json")
SHEETS = 6
EXAMPLES = 4 * SHEETS


def profile():
    obj = json.loads(RECORD.read_bytes())
    if (
        obj["format"] != "kestrel-angle-v1"
        or len(obj["records"]) != EXAMPLES
        or obj["order"] != probe.profile()["order"]
    ):
        raise ValueError("invalid angle record")
    return obj


def plan(i):
    if type(i) is not int or not 0 <= i < EXAMPLES:
        raise ValueError("unknown angle probe")
    group, slot = divmod(i, SHEETS)
    sheet = slot + (2 if group >= 2 and slot >= 4 else 0)
    step = (-1.0, 0.75) if group % 2 else (1.0, -0.75)
    return sheet, step, group >= 2, "gpu" if slot % 2 else "worker"


def scale_profile():
    obj = json.loads(WIDE.read_bytes())
    if (
        obj["format"] != "kestrel-scale-v1"
        or len(obj["records"]) != 16
        or obj["order"] != profile()["order"]
    ):
        raise ValueError("invalid upper-scale training record")
    return obj


def band_profile():
    obj = json.loads(BAND.read_bytes())
    if (
        obj["format"] != "kestrel-band-v2"
        or len(obj["records"]) != 32
        or obj["order"] != profile()["order"]
    ):
        raise ValueError("invalid multi-scale training record")
    return obj


def scale_plan(i):
    """Four sharp sheets in each direction, then the same four area sampled.

    The last sheet uses the integer route on both footprints. The other
    three alternate routes and swap them on the second pass. The inputs
    and worker replies are part of each training record.
    """
    if type(i) is not int or i not in range(16):
        raise ValueError("unknown upper-scale probe")
    group, sheet = divmod(i, 4)
    step = (-1.25, 0.5) if group % 2 else (1.25, -0.5)
    worker = sheet == 3 or (sheet + group // 2) % 2
    return sheet, step, group >= 2, "worker" if worker else "gpu"


def resolution(i):
    plan(i)
    return {2: (1248, 702), 3: (1312, 738)}.get(i % SHEETS, (1280, 720))


def sources():
    files = core.lark.sources(core.lark.profile())
    clock.compose(files)
    display.compose(files, network=False, training=True)
    return files


def build(output, tools):
    files = sources()
    before = core.v.r.pins(files)
    core.lark.flint.beam.stage(output, tools)
    probe.instrument(output, files, oriented=True)
    folder = output / "compositor"
    hashes = core.v.compile_files("kestrel-angle", folder, tools, files)
    hashes["tally"] = layout.compile_tally(folder, tools)
    return before, hashes


def stage(output, tools):
    base, hashes = build(output, tools)
    rec = profile()
    if base != rec["base"] or hashes != rec["shaders"]:
        raise ValueError("changed angle probe")
    return hashes


def selection(wide, near):
    if wide and near:
        raise ValueError("choose one set of training observations")
    return band_profile() if near else scale_profile() if wide else profile()


def sample(i, *, wide=False, near=False):
    """Retain the original 738p initializer and pair its shots at 720p and 702p."""
    if wide and near:
        raise ValueError("choose one scale group")
    if near:
        if type(i) is not int or i not in range(32):
            raise ValueError("unknown multi-scale probe")
        return scale_plan(i % 16), (1280, 720) if i < 16 else (1248, 702)
    if wide:
        return scale_plan(i), (1312, 738)
    return plan(i), resolution(i)


def validate(meta, *, wide=False, near=False):
    rec = profile()
    if probe.order_digest(meta["tiles"]) != rec["order"]:
        raise ValueError("angle split changed")
    if meta["records"] != selection(wide, near)["records"]:
        raise ValueError("training observations changed")
    for key in ("probe", "worker"):
        if len(meta[key]) != 64 or not all(c in "0123456789abcdef" for c in meta[key]):
            raise ValueError("invalid angle executable")
    return {key: meta[key] == rec[key] for key in ("probe", "worker")}


def collect(bank, exe, worker, folder, *, wide=False, near=False):
    images = probe.finch.sk.load(bank)
    tiles = probe.training_tiles(images)
    if probe.order_digest(tiles) != profile()["order"]:
        raise ValueError("unexpected angle tiles")
    selected = selection(wide, near)
    folder.mkdir()
    records = []
    for i in range(len(selected["records"])):
        shot, size = sample(i, wide=wide, near=near)
        data, row = probe.capture(
            i,
            images,
            tiles,
            exe,
            worker,
            sample=shot,
            size=size,
        )
        if row != selected["records"][i]:
            raise ValueError(f"changed training sample {i}")
        np.savez(folder / f"{i:02d}.npz", **data)
        records.append(row)
        print(i, row["digest"], flush=True)
    meta = {
        "worker": probe.pan.digest(worker),
        "probe": probe.pan.digest(exe),
        "tiles": tiles.tolist(),
        "records": records,
    }
    (folder / "probe.json").write_text(json.dumps(meta, sort_keys=True) + "\n")
    print("Matching executables", validate(meta, wide=wide, near=near))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    modes = parser.add_subparsers(required=True, dest="mode")
    compiler = modes.add_parser("stage")
    compiler.add_argument("output", type=Path)
    compiler.add_argument("--tools", type=Path, required=True)
    capture = modes.add_parser("collect")
    for name in ("bank", "exe", "worker", "folder"):
        capture.add_argument(name, type=Path)
    choose = capture.add_mutually_exclusive_group()
    choose.add_argument("--wide", action="store_true", help="738p initialization")
    choose.add_argument("--near", action="store_true", help="matched 720p and 702p")
    args = parser.parse_args()
    if args.mode == "stage":
        print(json.dumps(stage(args.output, args.tools), sort_keys=True))
    else:
        collect(
            args.bank,
            args.exe,
            args.worker,
            args.folder,
            wide=args.wide,
            near=args.near,
        )
