#!/usr/bin/env python3
"""Render independent sequences and measure spatial SR through the actual Vulkan chain.

No device or cached data. KNOTS_REF computes quantized HTP responses on
the CPU. Chain replay uses the delayed input that owns each response.
All responses are present by construction. Do not use this to time HTP.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile

import numpy as np
import pairs
from comparison import CURVES

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"temporal_bench"))
from ratio import check_replay
from readback import rotation
from sr_reference import checked, planes
from trajectories import offsets

SCENES = {"forest_turn": 924, "town_strafe": 779, "mix_pan": 799}
# Separate camera paths and texture seeds for the final default check.
VALIDATION = {"forest_walk": 2041, "town_turn": 3628, "mix_strafe": 4756}
SIZES = ["640x360", "853x480", "960x540", "1152x648", "1280x720",
         "1365x767", "1440x810", "1918x1078"]
FRAMES = 24

# Disjoint from the fitting and calibration scenes. A mixture of pixel
# rates, aspect ratios, pauses, disocclusions, a cut and one-axis changes.
# Values are (texture seed, render size, camera samples per second).
MOTION = {
    "town_pan": (19370, "1280x720", 120),
    "mix_strafe": (19423, "1152x648", 60),
    "forest_walk": (19476, "960x540", 42),
    "scrub_pan": (19529, "1440x810", 32),
    "town_walk": (19582, "1365x767", 50),
    "mix_turn": (19635, "853x480", 45),
    "forest_pan": (19688, "1278x718", 240),
    "town_strafe": (19741, "1920x720", 30),
    "scrub_walk": (19794, "1089x1080", 30),
    "mix_pan": (19847, "1919x1079", 110),
    "mix_rest": (19900, "1504x846", 30),
    "forest_rest": (19953, "672x378", 30),
    "town_stopgo": (20006, "961x541", 30),
    "mix_cut": (20059, "1281x721", 30),
    "forest_stopgo": (20112, "992x558", 40),
    "town_turn": (20165, "1600x900", 80),
}
MOTION_FRAMES = 32

# Keep a second set of paths and textures for checking model selection.
# At 48 frames a stop-and-go path has a full 16-frame pause between pans
# and walks. Large enlargements and one-axis resizes are intentional.
STRESS = {
    "forest_pan": (31023, "1147x647", 50),
    "forest_strafe": (31070, "1920x795", 92),
    "forest_cut": (31117, "959x539", 30),
    "forest_turn": (31164, "853x479", 36),
    "forest_stopgo": (31211, "1421x799", 57),
    "forest_rest": (31258, "1707x960", 60),
    "town_pan": (31305, "933x1080", 98),
    "town_strafe": (31352, "1366x768", 30),
    "town_cut": (31399, "1279x719", 40),
    "town_walk": (31446, "1281x720", 80),
    "town_stopgo": (31493, "1536x864", 39),
    "town_rest": (31540, "481x271", 32),
    "mix_pan": (31587, "1501x845", 114),
    "mix_turn": (31634, "960x540", 54),
    "mix_cut": (31681, "1629x928", 45),
    "mix_walk": (31728, "1919x1080", 38),
    "mix_stopgo": (31775, "1113x741", 30),
    "mix_rest": (31822, "1280x720", 60),
    "scrub_pan": (31869, "1920x1079", 44),
    "scrub_turn": (31916, "1249x702", 77),
    "scrub_strafe": (31963, "1619x963", 58),
    "scrub_walk": (32010, "961x540", 60),
    "scrub_stopgo": (32057, "713x401", 33),
    "scrub_rest": (32104, "479x269", 40),
}
STRESS_FRAMES = 48
OUTPUT = 1920*1080


def shape(value):
    if re.fullmatch(r"[1-9]\d{0,3}x[1-9]\d{0,3}", value):
        w, h = map(int, value.split("x"))
        if 64 <= w <= 1920 and 64 <= h <= 1080 and w*h < OUTPUT:
            return w, h
    raise argparse.ArgumentTypeError("expected WxH below 1920x1080, minimum 64 per axis")


def run(cmd, folder):
    result = subprocess.run(cmd, cwd=folder, text=True, capture_output=True)
    if result.returncode:
        raise RuntimeError(f"{cmd} failed ({result.returncode})\n{result.stderr[-800:]}")
    return result


def luma(rgba):
    y = rgba[..., 0]*np.float32(.2126) + rgba[..., 1]*np.float32(.7152) + rgba[..., 2]*np.float32(.0722)
    return (y+.5).astype("u1")


def render(args, scene, size, folder, truth=False, aa=False, frames=FRAMES, jitter=False, fps=30,
           output=(1920, 1080), layers=False, hidden=False):
    job, path = scene.split("_")
    pattern = ("rgss2" if aa else "rgss") if jitter else "off"
    run([args.render, folder/"tex", folder, job, path, str(frames), f"seed={args.seeds[scene]}",
         f"in={size[0]}x{size[1]}", f"out={output[0]}x{output[1]}", f"pattern={pattern}",
         f"truth={int(truth)}", f"fps={fps}",
         *(["layers=1"] if layers else []), *(["hud=hidden"] if hidden else [])], folder)
    if jitter:
        # Render offsets are in raster pixels. The layer and accumulator
        # both use pixels of the image *after* the 2x2 coverage resolve.
        label_file = folder/"labels.txt"
        labels = np.loadtxt(label_file, ndmin=2)
        labels[:, 2:] = offsets(labels, 2 if aa else 1, frames)
        if aa:
            np.savetxt(label_file, labels, fmt="%d %d %.3f %.3f")
    if aa:
        w, h = size
        raw = np.memmap(folder/"in.rgba", "u1", "r").reshape(frames,h,w,4)
        with (folder/"aa.rgba").open("wb") as out:
            for f in raw:
                img = f[::2, ::2].astype("u2") + f[1::2, ::2] + f[::2, 1::2] + f[1::2, 1::2]
                ((img+2)//4).astype("u1").tofile(out)
        (folder/"aa.rgba").replace(folder/"in.rgba")


def check_order(labels, trace, jitter):
    """A locked accumulator can still misinterpret motion as a label slip."""
    rows = [line.split() for line in trace.splitlines()]
    if [r[:2] for r in rows] != [line.split()[:2] for line in labels.splitlines()]:
        raise ValueError("replayed image and source order differ")
    if jitter:
        # Frame 13 supplies the previous sample for the first difference.
        # Deliberately slipped labels belong in slip.py, outside this test.
        for i, row in enumerate(rows[13:], 13):
            if len(row) != 8 or rotation(row) != 0:
                raise ValueError(f"missing or incorrect phase rotation at frame {i}")


def replay(args, folder, w, h, ow, oh, count, score, jitter=False, *,
           select=None, full_chain=None, expected_locks=None):
    """Send the same inputs and capture order through every spatial route."""
    src = folder/"in.rgba"
    labels = folder/"labels.txt"
    if src.stat().st_size != count*w*h*4 or len(labels.read_text().splitlines()) != count:
        raise ValueError("incomplete source")
    # The accumulator sharpens the displayed result. Use the same 20%
    # post-filter and unsharpened spatial history for all jittered runs.
    arms = {
        "plain": ["grid=off", "sharp=0.20"],
        "base": ["grid=any", "grid_strength=0", "sharp=0.20" if jitter else "sharp=0"],
        "lite": ["grid=lite", "sharp=0.20"],
        "gpu": ["grid=any", "sharp=0.20" if jitter else f"sharp={args.gpu/100:.2f}"],
    }
    if not jitter:
        arms.update(gsr=["stock=3:75"], fsr20=["stock=4:20"], fsr75=["stock=4:75"])
    if getattr(args, "grid_full", False):
        arms["full"] = ["grid=full", "sharp=0.20"]
    if args.previous:
        arms["previous"] = ["grid=any", "sharp=0.20"]
    if args.curves:
        for level in CURVES["fsr"]:
            arms[f"fsr{level}"] = [f"stock=4:{level}"]
        for level in CURVES["gpu"]:
            arms[f"gpu{level}"] = ["grid=any", f"sharp={level/100:.2f}"]
        if args.previous:
            for level in CURVES["previous"]:
                arms[f"previous{level}"] = ["grid=any", f"sharp={level/100:.2f}"]
    if args.reference:
        gray, packets = folder/"gray", folder/"knots"
        with gray.open("wb") as f:
            for rgba in np.memmap(src, "u1", "r").reshape(-1,h,w,4):
                luma(rgba).tofile(f)
        levels = {"npu": 0 if jitter else args.npu}
        if args.npu_curves:
            levels.update({f"npu{level}": level for level in CURVES["npu"]})
        for name, level in levels.items():
            arms[name] = (["acc_knots=knots", "sharp=0.20"] if jitter else
                          ["knots=knots", f"sharp={level/100:.2f}"])

    presets = {f"gpu{args.gpu}": "gpu", f"npu{args.npu}": "npu", "previous20": "previous"}
    if select is not None:
        if not select or set(select) - arms.keys():
            raise ValueError("empty or unknown replay selection")
        arms = {k: v for k, v in arms.items() if k in select}
    scores = {}
    for name, params in arms.items():
        if presets.get(name) in scores:
            scores[name] = scores[presets[name]]
            continue
        if name.startswith("npu"):
            # Sharpness is folded into the worker's integer filters. Regenerate
            # the whole stream for each level, keeping only one on disk.
            with gray.open("rb") as fi, packets.open("wb") as fo:
                subprocess.run([args.reference, str(w), str(h), str(ow), str(oh), str(levels[name])],
                               stdin=fi, stdout=fo, check=True)
            if packets.stat().st_size != src.stat().st_size:
                raise ValueError("incomplete knot stream")
        chain = args.previous if name.startswith("previous") else args.chain
        if name == "full" and full_chain:
            chain = full_chain
        output = folder/"out.rgba"
        result = run([chain, src, labels, output, f"size={w}x{h}", f"out={ow}x{oh}",
                      f"temporal={int(jitter)}", *params], folder)
        locked = check_replay(count, jitter, output, ow*oh, result.stdout)
        if expected_locks is not None and locked != expected_locks:
            raise ValueError(f"{name}: unexpected temporal lock count")
        expected = 0 if name in ("plain", "gsr") or name.startswith("fsr") else count
        if f"Grid dispatches or matched responses: {expected}" not in result.stderr.splitlines():
            raise ValueError(f"{name}: unexpected correction coverage")
        check_order(labels.read_text(), result.stdout, jitter)
        if name.startswith("npu") and f"Replayed {count} aligned knot frames." not in result.stderr:
            raise ValueError("chain did not consume the NPU responses")
        scores[name] = score(output)
    return scores


def measure(args, folder, w, h, frames=FRAMES):
    files = planes(folder, frames * OUTPUT)

    def motion(output):
        metrics = json.loads(run([args.score, folder, output, "size=1920x1080"], folder).stdout)
        checked(files, metrics)
        if metrics.get("all", {}).get("share") != OUTPUT*(frames-14):
            raise ValueError("missing measurements")
        return metrics

    scores = replay(args, folder, w, h, 1920, 1080, frames, motion, jitter=args.accumulator)
    # /tmp is memory here: do not carry these through the next, larger render.
    for name in ("out.rgba", "gray", "knots"):
        (folder/name).unlink(missing_ok=True)
    return scores


def fixed_set(args):
    if args.motion_set:
        return MOTION, MOTION_FRAMES
    if args.stress_set:
        return STRESS, STRESS_FRAMES
    return {}, FRAMES


def sequence(args, scene):
    fixed, frames = fixed_set(args)
    sizes, fps = args.sizes, 30
    if fixed:
        _, size, fps = fixed[scene]
        sizes = [shape(size)]
    scores = {}
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        (folder/"tex").mkdir()
        run([sys.executable, "-c", pairs.PATCH, str(args.seeds[scene]),
             pairs.TEXTURES, folder/"tex"], folder)
        render(args, scene, (1280,720), folder, truth=True, frames=frames, fps=fps)
        # Keep the reference separate while rendering each new input.
        files = planes(folder, frames * OUTPUT)
        for name in files:
            (folder/name).rename(folder/(name+".ref"))
        for w, h in sizes:
            modes = (("raw", 1), ("aa", 2))
            if args.accumulator:
                modes = (("rgss_aa", 2),) if args.coverage else (("rgss", 1),)
            for mode, factor in modes:
                render(args, scene, (w*factor,h*factor), folder, aa=factor == 2,
                       jitter=args.accumulator, frames=frames, fps=fps)
                for name in files:
                    (folder/name).unlink(missing_ok=True)
                    (folder/name).hardlink_to(folder/(name+".ref"))
                key = f"{w}x{h}-{mode}"
                scores[key] = measure(args, folder, w, h, frames=frames)
                for name in files:
                    (folder/name).unlink()
                print(scene, key, flush=True, file=sys.stderr)
    return scores


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for name in ("chain", "render", "score"):
        p.add_argument(name, type=Path)
    p.add_argument("--reference", type=Path, help="knots_ref.cpp executable")
    p.add_argument("--previous", type=Path, help="chain with the initial grid=any model")
    p.add_argument("--scenes", nargs="+", help="subset of the selected scene set")
    scenes = p.add_mutually_exclusive_group()
    scenes.add_argument("--validation", action="store_true", help="use the second set of scenes and seeds")
    scenes.add_argument("--motion-set", action="store_true",
                        help="run the 16 motion tests at their fixed sizes and camera rates")
    scenes.add_argument("--stress-set", action="store_true",
                        help="run 24 longer clips with odd dimensions, pauses, cuts and changes on one axis")
    p.add_argument("--sizes", nargs="+", type=shape)
    p.add_argument("--gpu", type=int, metavar="PERCENT", help="GPU sharpening (default 0)")
    p.add_argument("--npu", type=int, metavar="PERCENT", help="NPU sharpening (default 0)")
    p.add_argument("--curves", action="store_true")
    p.add_argument("--grid-full", action="store_true",
                   help="include the older Full model at exact and neighboring sizes")
    p.add_argument("--npu-curves", action="store_true", help="rerun the integer reference for each NPU setting")
    p.add_argument("--accumulator", action="store_true",
                   help="compare RGSS inputs under temporal lock with a common 20 percent output sharpening")
    p.add_argument("--coverage", action="store_true",
                   help="with --accumulator, render each jittered frame with 2x2 coverage")
    p.add_argument("--jobs", type=int, default=1)
    a = p.parse_args()
    if a.coverage and not a.accumulator:
        p.error("--coverage requires --accumulator. Spatial runs already include both inputs.")
    if a.npu_curves and not a.reference:
        p.error("--npu-curves requires --reference")
    if a.accumulator and (a.curves or a.npu_curves or a.gpu is not None or a.npu is not None):
        p.error("--accumulator uses fixed output sharpening. Omit the spatial sharpness options.")
    a.gpu = 0 if a.gpu is None else a.gpu
    a.npu = 0 if a.npu is None else a.npu
    a.seeds = VALIDATION if a.validation else SCENES
    fixed, frames = fixed_set(a)
    if fixed:
        if a.sizes:
            p.error("this set fixes a size for each scene")
        a.seeds = {scene: spec[0] for scene, spec in fixed.items()}
    a.sizes = a.sizes or [shape(s) for s in SIZES]
    if a.scenes is None:
        a.scenes = list(a.seeds)
    if any(s not in a.seeds for s in a.scenes):
        p.error("available scenes are " + ", ".join(a.seeds))
    if not 0 <= a.gpu <= 100 or not 0 <= a.npu <= 100 or a.jobs < 1:
        p.error("expected 0..100 percent and positive jobs")
    if len(set(a.scenes)) != len(a.scenes) or len(set(a.sizes)) != len(a.sizes):
        p.error("choose distinct sizes and scenes")
    paths = {}
    for key, value in vars(a).items():
        if isinstance(value, Path):
            paths[key] = hashlib.sha256(value.read_bytes()).hexdigest()
            setattr(a, key, value.resolve())
    with ThreadPoolExecutor(a.jobs) as pool:
        data = dict(zip(a.scenes, pool.map(lambda s: sequence(a, s), a.scenes)))
    settings = dict(post=20) if a.accumulator else dict(gpu=a.gpu, npu=a.npu)
    if a.coverage:
        settings["coverage"] = 2
    if fixed:
        settings["fps"] = {s: fixed[s][2] for s in a.scenes}
    print(json.dumps(dict(frames=frames, seeds={s: a.seeds[s] for s in a.scenes},
                          sha256=paths, scores=data, **settings), indent=1))


if __name__ == "__main__":
    main()
