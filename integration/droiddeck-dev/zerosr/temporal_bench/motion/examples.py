"""Generate motion training examples only from the procedural scrub and mix scenes."""

import argparse
import hashlib
import json
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

import cv2
import numpy as np

BENCH = Path(__file__).resolve().parents[1]
sys.path[1:1] = [str(BENCH), str(BENCH.parent / "spatial")]
from pairs import PATCH, TEXTURES
from sr_reference import planes
from trajectories import motion, offsets

from motion_plan import CASES, FRAMES, PHASE_WIDTH, WIDTH, setup

cv2.setNumThreads(1)


def digest(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def filter_images(cfg, folder, draw, rng):
    iw, ih = cfg["input"]
    src = folder / "in.rgba"
    labels = offsets(np.loadtxt(folder / "labels.txt"), count=FRAMES)
    kind = cfg["kind"]
    if kind == "raw":
        return
    if kind == "coverage":
        big = folder / "large"
        big.mkdir()
        draw(big, 2)
        offsets(np.loadtxt(big / "labels.txt"), 2, FRAMES)
        high = np.memmap(big / "in.rgba", "u1", "r", shape=(FRAMES, ih * 2, iw * 2, 4))
        with src.open("wb") as f:
            for frame in high:
                acc = frame[::2, ::2].astype("u2") + frame[1::2, ::2] + frame[::2, 1::2] + frame[1::2, 1::2]
                ((acc + 2) // 4).astype("u1").tofile(f)
        return
    frames = np.memmap(src, "u1", "r+", shape=(FRAMES, ih, iw, 4))
    if kind == "temporal":
        # Simulate an upstream filter. Only the renderer uses its vectors.
        vel = np.memmap(folder / "motion.rg16f", "<f2", "r", shape=(FRAMES, ih, iw, 2))
        xy = np.indices((ih, iw), dtype="f4")[::-1].transpose(1, 2, 0)
    sigma = float(rng.uniform(0.53, 1.06))
    noise = float(rng.uniform(3.0, 9.0))
    for t, frame in enumerate(frames):
        rgb = frame[:, :, :3].astype("f4")
        if kind == "blur":
            rgb = cv2.GaussianBlur(rgb, (7, 7), sigma)
        elif kind == "grain":
            rgb += rng.normal(0, noise, (ih, iw, 1)).astype("f4")
        elif kind == "temporal":
            if t and cfg["sequence"] != "tour" and not (cfg["sequence"] == "cut" and t == FRAMES // 2):
                lookup = xy + vel[t].astype("f4") + labels[t - 1] - labels[t]
                old = cv2.remap(
                    frames[t - 1, :, :, :3], lookup, None, cv2.INTER_LINEAR, borderMode=cv2.BORDER_REPLICATE
                )
                lo = cv2.erode(rgb, None)
                hi = cv2.dilate(rgb, None)
                rgb = 0.45 * rgb + 0.55 * np.clip(old, lo, hi)
        else:
            raise ValueError(kind)
        frame[:, :, :3] = np.rint(rgb).clip(0, 255).astype("u1")
    frames.flush()


def luma(rgb):
    c = rgb.astype("f4")
    return (c[..., 0] + 2 * c[..., 1] + c[..., 2]) * (0.25 / 255.0)


def sample(folder, w, h, locked, rng, width=WIDTH):
    def image(name, dtype, components=1):
        a = np.memmap(folder / name, dtype, "r")
        return a.reshape(FRAMES, w * h, components)

    x = image("predict.bin", "<f2", width)
    truth = image("truth.rgba", "u1", 4)
    flow = image("flow.bin", "<f2", 2)
    uid = image("instance.u32", "<u4")[:, :, 0]
    alpha = image("coverage.r8", "u1")[:, :, 0]
    classes = image("id.bin", "u1")[:, :, 0]
    rows = []
    for t in range(1, FRAMES):
        if not locked[t]:
            continue
        available = np.flatnonzero(x[t, :, 31] > 0.5)
        if not len(available):
            continue
        pixels = rng.choice(available, min(40000, len(available)), replace=False)
        base = x[t, pixels].astype("f4")
        y = luma(truth[t, pixels])
        # Keep ordinary areas too. Edges and larger errors get extra weight.
        p = 1.0 + np.minimum(8 * base[:, 28], 2.0) + np.minimum(35 * np.abs(base[:, 29] - y), 2.5)
        chosen = rng.choice(
            len(pixels), min(len(pixels), 3500), p=p.astype("f8") / p.sum(dtype="f8"), replace=False
        )
        pos = pixels[chosen]
        this = base[chosen]
        dx, dy = flow[t, pos].astype("f4").T
        safe = np.isfinite(dx) & np.isfinite(dy) & (np.abs(dx) <= w) & (np.abs(dy) <= h)
        u = pos % w + np.rint(np.where(safe, dx, 0)).astype(int)
        v = pos // w + np.rint(np.where(safe, dy, 0)).astype(int)
        past = (v * w + u).clip(0, w * h - 1)
        valid = safe & (u >= 0) & (u < w) & (v >= 0) & (v < h) & locked[t - 1]
        valid &= (uid[t, pos] == uid[t - 1, past]) & (alpha[t, pos] == 0) & (alpha[t - 1, past] == 0)
        valid &= x[t - 1, past, 31] > 0.5
        previous = x[t - 1, past]
        # Current horizontal or vertical colour difference. Do not wrap
        # the right edge or give the loss a neighbour with no predictor.
        down = rng.integers(0, 2, len(pos)).astype(bool)
        adjacent = (pos + np.where(down, w, 1)).clip(0, w * h - 1)
        spatial = np.where(down, pos // w < h - 1, pos % w < w - 1) & (x[t, adjacent, 31] > 0.5)
        pair = np.column_stack(
            (
                this,
                previous,
                x[t, adjacent],
                y[chosen],
                luma(truth[t - 1, past]),
                luma(truth[t, adjacent]),
                valid,
                spatial,
                classes[t, pos],
                alpha[t, pos] / 255.0,
                down,
            )
        )
        if not np.isfinite(pair).all():
            raise ValueError("non-finite predictor or reference")
        rows.append(pair.astype("<f2"))
    return np.vstack(rows) if rows else np.empty((0, 3 * width + 8), "<f2")


def collect(cfg, rng, folder, render, chain, control, width=WIDTH):
    def run(*args, validate=False):
        env = dict(os.environ)
        if validate:
            env.update(
                VK_INSTANCE_LAYERS="VK_LAYER_KHRONOS_validation",
                VK_LAYER_ENABLES="VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT",
            )
        p = subprocess.run(args, cwd=folder, capture_output=True, text=True, env=env, check=False)
        if p.returncode or re.search(r"VUID-|Validation Error|SYNC-HAZARD", p.stdout + p.stderr):
            raise RuntimeError(f"{args[0]} {p.returncode}\n{p.stdout[-2000:]}\n{p.stderr[-2000:]}")
        return p

    tex = folder / "tex"
    tex.mkdir()
    run(sys.executable, "-c", PATCH, str(cfg["seed"]), TEXTURES, tex)
    iw, ih = cfg["input"]
    w, h = cfg["output"]

    def draw(dest, factor):
        run(
            render,
            tex,
            dest,
            cfg["scene"],
            cfg["sequence"],
            str(FRAMES),
            f"in={iw * factor}x{ih * factor}",
            f"out={w}x{h}",
            "pattern=rgss" if factor == 1 else "pattern=rgss2",
            f"seed={cfg['seed']}",
            f"fps={cfg['fps']}",
            f"bias={cfg['bias']}",
            f"wind={cfg['wind']}",
            f"hud={cfg['hud']}",
            "spp=9",
            f"inputs={int(cfg['linear'] and factor == 1)}",
            f"truth={int(factor == 1)}",
            "witness=1",
        )

    draw(folder, 1)
    planes(folder, FRAMES * w * h)
    filter_images(cfg, folder, draw, rng)

    def replay(exe, name):
        return run(
            exe,
            "in.rgba",
            "labels.txt",
            name,
            f"size={iw}x{ih}",
            f"out={w}x{h}",
            "temporal=1",
            "grid=any",
            "post_motion=1",
            f"sharp={cfg['sharp']}",
            f"ms={1000 // cfg['fps']}",
            validate=bool(control),
        )

    result = replay(chain, "out.rgba")
    if control:
        replay(control, "control.rgba")
        a = np.fromfile(folder / "control.rgba", "u1")
        b = np.fromfile(folder / "out.rgba", "u1")
        delta = np.abs(a.astype("i2") - b)
        if len(a) != FRAMES * w * h * 4 or delta.max() > 1 or delta.mean() > 0.002:
            raise ValueError("capture changed output")
    locked = motion(result.stdout, np.loadtxt(folder / "labels.txt"))
    rows = sample(folder, w, h, locked, rng, width)
    return rows, {
        "input": digest(folder / "in.rgba"),
        "truth": digest(folder / "truth.rgba"),
        "output": digest(folder / "out.rgba"),
        "usable": locked.astype(int).tolist(),
    }


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("root", type=Path)
    ap.add_argument("render", type=Path)
    ap.add_argument("chain", type=Path)
    ap.add_argument(
        "--control", type=Path, help="check capture against a baseline and enable Vulkan validation"
    )
    ap.add_argument("--start", type=int, default=0)
    ap.add_argument("--end", type=int, default=CASES)
    ap.add_argument("--phase", action="store_true", help="Read the extended phase capture")
    args = ap.parse_args()
    width = PHASE_WIDTH if args.phase else WIDTH
    if not 0 <= args.start < args.end <= CASES:
        ap.error("invalid index range")
    render = args.render.resolve(strict=True)
    chain = args.chain.resolve(strict=True)
    control = args.control.resolve(strict=True) if args.control else None
    args.root.mkdir(parents=True, exist_ok=True)
    deps = {"render": digest(render), "chain": digest(chain)}
    for i in range(args.start, args.end):
        spec, rng = setup(i)
        data = args.root / f"rows-{i:03}.npy"
        receipt = data.with_suffix(".json")
        if receipt.exists():
            record = json.loads(receipt.read_text())
            if (record["programs"] != deps or record["spec"] != spec or record["sha"] != digest(data)
                    or np.load(data, mmap_mode="r", allow_pickle=False).shape != (record["rows"], width * 3 + 8)):
                raise ValueError(f"stale samples at {i}")
            if not control or record["validated"]:
                continue
        with tempfile.TemporaryDirectory() as tmp:
            rows, report = collect(spec, rng, Path(tmp), render, chain, control, width)
        if receipt.exists():
            if not np.array_equal(rows, np.load(data)):
                raise ValueError(f"validation changed rows at {i}")
        else:
            np.save(data, rows)
        report.update(spec=spec, programs=deps, sha=digest(data), validated=bool(control), rows=len(rows))
        receipt.write_text(json.dumps(report, indent=2) + "\n")
        print(i, spec["kind"], spec["scene"], spec["sequence"], len(rows), flush=True)


if __name__ == "__main__":
    main()
