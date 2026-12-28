"""Extract the residual-velocity training examples from a pinned CPU Vulkan replay."""

import argparse
import hashlib
import json
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np

import velocity_grid as grid
from motion_plan import setup

COUNT = 120
KEYS = ("x", "vectors", "weights", "goal", "edge")


def digest(p):
    with p.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def write_rows(root, rows, report):
    out = root / f"motion-{report['index']:03}.npz"
    report = {**report, "count": len(rows.get("goal", []))}
    # The engine identity, target and mask are never part of the feature vector.
    with out.open("xb") as f:
        np.savez(f, **{k: rows[k].astype("<f2") for k in KEYS if rows})
    report["sha"] = digest(out)
    with out.with_suffix(".json").open("x") as f:
        json.dump(report, f, sort_keys=True, indent=2)
        f.write("\n")
    print(report["index"], report["count"], report["sha"], flush=True)


def render_case(f, cfg, rng, index, render, chain):
    import examples as ex

    T = ex.FRAMES

    def run(*args):
        r = subprocess.run(args, cwd=f, capture_output=True, text=True, check=False)
        if r.returncode or any(
            word in r.stderr + r.stdout for word in ("VUID-", "SYNC-HAZARD", "Validation Error")
        ):
            raise RuntimeError((str(args[0]), r.returncode, r.stderr[-800:], r.stdout[-160:]))
        return r

    tex = f / "tex"
    tex.mkdir()
    run(sys.executable, "-B", "-c", ex.PATCH, str(cfg["seed"]), ex.TEXTURES, tex)
    iw, ih = cfg["input"]
    w, h = cfg["output"]

    def draw(dest, j):
        p = run(
            render,
            tex,
            dest,
            cfg["scene"],
            cfg["sequence"],
            str(T),
            f"in={iw * j}x{ih * j}",
            f"out={w}x{h}",
            "pattern=rgss" if j == 1 else "pattern=rgss2",
            f"seed={cfg['seed']}",
            f"fps={cfg['fps']}",
            f"bias={cfg['bias']}",
            f"wind={cfg['wind']}",
            f"hud={cfg['hud']}",
            "spp=9",
            f"inputs={int(cfg['linear'] and j == 1)}",
            f"truth={int(j == 1)}",
            "witness=1",
        )
        if "llvmpipe" not in p.stdout:
            raise ValueError("expected llvmpipe capture")
        return p

    report = draw(f, 1)
    print("rendered", index, report.stdout.strip().split(" -> ")[-1], flush=True)
    ex.planes(f, T * w * h)
    ex.filter_images(cfg, f, draw, rng)
    p = run(
        chain,
        "in.rgba",
        "labels.txt",
        "out.rgba",
        f"size={iw}x{ih}",
        f"out={w}x{h}",
        "temporal=1",
        "grid=any",
        "post_motion=1",
        f"sharp={cfg['sharp']}",
        f"ms={1000 // cfg['fps']}",
        "state=state",
    )
    rows = np.array(
        [
            [int(n) for n in row.split()[1:]]
            for row in p.stderr.splitlines()
            if row.startswith("state_frame ")
        ],
        dtype=np.int32,
    )
    if (
        rows.shape != (T, 7)
        or not np.array_equal(rows[:, 0], np.arange(T))
        or not np.all(rows[:, 3] == 1)
    ):
        raise ValueError("lost submission")

    def read(name, typ, w, h, c=1):
        return np.memmap(f / name, typ, "r").reshape((T, h, w) + (() if c == 1 else (c,)))

    inp = read("in.rgba", "u1", iw, ih, 4)
    labels = np.loadtxt(f / "labels.txt")
    ex.motion(p.stdout, labels)
    sw, sh = iw // 2, ih // 2
    tw, th = (sw + 7) // 8, (sh + 7) // 8
    state = np.memmap(f / "state", "u1", "r").reshape(T, -1)
    tiles = state[:, : th * tw * 32].view("f2").reshape(T, 4, th, tw, 4)
    planes = state[:, th * tw * 32 :].reshape(T, 3, sh, sw, 4)
    valid = rows[:, 5].astype(bool)
    if not np.isfinite(tiles[valid]).all() or not np.isfinite(planes[valid, 0].view("<f2")).all():
        raise ValueError("bad motion capture")
    truth = read("truth.rgba", "u1", w, h, 4)
    instance = read("instance.u32", "<u4", w, h)
    coverage = read("coverage.r8", "u1", w, h)
    flow = read("flow.bin", "<f2", w, h, 2)
    y, x = np.mgrid[:sh, :sw]
    # Stratify by output phase across independent runs.
    sample_x = np.minimum(w - 1, ((x + 0.15 + 0.7 * rng.random((sh, sw))) * w / sw).astype("i"))
    sample_y = np.minimum(h - 1, ((y + 0.15 + 0.7 * rng.random((sh, sw))) * h / sh).astype("i"))
    vx = flow[:, sample_y, sample_x]
    mask = np.zeros((T, sh, sw), "u1")
    edge = np.zeros_like(mask)
    for t in range(1, T):
        tx, ty = np.moveaxis(np.rint(np.nan_to_num(vx[t].astype("f"))).astype("i"), -1, 0)
        tx = tx + sample_x
        ty = ty + sample_y
        ok = (tx >= 0) & (tx < w) & (ty >= 0) & (ty < h) & np.isfinite(vx[t]).all(-1)
        ty = ty.clip(0, h - 1)
        tx = tx.clip(0, w - 1)
        ok &= instance[t, sample_y, sample_x] == instance[t - 1, ty, tx]
        ok &= (coverage[t, sample_y, sample_x] == 0) & (coverage[t - 1, ty, tx] == 0)
        mask[t] = ok
        yuv = truth[t, :, :, 1].astype("i")
        dx = (
            yuv[sample_y, (sample_x + 1).clip(0, w - 1)]
            - yuv[sample_y, (sample_x - 1).clip(0, w - 1)]
        )
        dy = (
            yuv[(sample_y + 1).clip(0, h - 1), sample_x]
            - yuv[(sample_y - 1).clip(0, h - 1), sample_x]
        )
        edge[t] = np.maximum(np.abs(dx), np.abs(dy))

    return grid.extract(
        {
            "meta": json.dumps({"cfg": cfg}),
            "green": inp[..., 1],
            "planes": planes,
            "status": rows,
            "labels": labels.astype("f4"),
            "tiles": tiles,
            "mask": mask,
            "edge": edge,
            "truth": vx,
        },
        index,
    )


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("output", type=Path)
    ap.add_argument("render", type=Path)
    ap.add_argument("chain", type=Path)
    ap.add_argument("--start", type=int, default=0)
    ap.add_argument("--end", type=int, default=COUNT)
    args = ap.parse_args()
    if not 0 <= args.start < args.end <= COUNT:
        ap.error("invalid sample indices")
    render = args.render.resolve(strict=True)
    chain = args.chain.resolve(strict=True)
    inputs = {
        "chain": digest(chain),
        "render": digest(render),
        "sampling": digest(Path(__file__)),
        "grid": digest(Path(grid.__file__)),
    }
    args.output.mkdir(parents=True, exist_ok=True)
    for i in range(args.start, args.end):
        spec, rng = setup(i)
        with tempfile.TemporaryDirectory() as temp:
            folder = Path(temp)
            rows = render_case(folder, spec, rng, i, render, chain)
            source = {
                p: digest(folder / p)
                for p in (
                    "in.rgba",
                    "labels.txt",
                    "out.rgba",
                    "truth.rgba",
                    "instance.u32",
                    "flow.bin",
                    "coverage.r8",
                    "state",
                )
            }
            write_rows(
                args.output, rows, {"programs": inputs, "spec": spec, "index": i, "files": source}
            )


if __name__ == "__main__":
    main()
