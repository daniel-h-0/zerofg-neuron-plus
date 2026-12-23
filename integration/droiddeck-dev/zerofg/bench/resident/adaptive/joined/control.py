"""Isolate FG with clean 1080p endpoints from the analytic replay, keeping odd times hidden."""
import argparse
import hashlib
import json
from pathlib import Path

import numpy as np
from replay import analytic_regions, analytic_targets, check, grade, interpolate, sha


def run(args, report):
    pin = sha(args.renderer)
    check(pin == report["renderer"] and bool(args.glyphs) == report["glyphs"], "replay mismatch")
    boxes = analytic_regions(args.glyphs)
    runs = {}
    result = dict(renderer=pin, scenes={}, results={"native": runs})
    for name, direction in (("forward", 1), ("reverse", -1)):
        if name not in report["scenes"]:
            continue
        targets, groups = analytic_targets(direction, args.glyphs)
        h = hashlib.sha256()
        for frame in targets:
            h.update(frame)
        scene = dict(groups=groups, truth_sha256=h.hexdigest())
        check(scene == report["scenes"][name], "reference or timing changed")
        result["scenes"][name] = scene
        real = np.stack(targets[::2])
        modes = {}
        for mode in ("69", "70"):
            mid = interpolate(args.renderer, mode, real)
            check(np.array_equal(mid[:4], real[:4]), "changed still")
            modes[mode] = dict(sha256=hashlib.sha256(mid).hexdigest(),
                               scores=grade(real, mid, targets, groups, boxes))
            del mid
        runs[name+"-clean"] = dict(midpoints=modes, input_sha256=hashlib.sha256(real).hexdigest())
        del targets, real
    check(runs and pin == sha(args.renderer), "no replay or renderer changed")
    return result


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    for arg in ("renderer", "replay", "out"):
        p.add_argument(arg, type=Path)
    p.add_argument("--glyphs", type=Path)
    args = p.parse_args()
    check(not args.out.exists(), "fresh output required")
    args.renderer = args.renderer.resolve()
    data = run(args, json.loads(args.replay.read_text(encoding="utf8")))
    with args.out.open("x", encoding="utf8") as f:
        json.dump(data, f, indent=2, allow_nan=False)
