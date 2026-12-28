"""Compare four kinds of game input with and without projection jitter.

Run each arm on a shared 720p sequence, with the native-resolution
supersampled reference, motion, HUD and draw IDs held fixed. The soft
and native groups are resampling diagnostics. Direct and coverage have
their own low-resolution renders.
"""

import argparse
import json
import sys
import tempfile
from functools import partial
from pathlib import Path
from types import SimpleNamespace

import numpy as np
import paired
import pairs
import qualify
import video_scores
from sr_reference import checked, planes
from trajectories import composite

OUTPUT = (1280, 720)
SIZES = (
    (640, 360),
    (781, 433),
    (854, 480),
    (959, 539),
    (1183, 665),
    (1278, 718),
    (514, 289),
    (702, 390),
    (853, 480),
    (962, 543),
    (1072, 603),
    (1280, 517),
    (639, 361),
    (739, 417),
    (852, 480),
    (960, 540),
    (1089, 615),
    (1279, 719),
    (595, 335),
    (689, 387),
    (818, 460),
    (983, 553),
    (1117, 628),
    (987, 720),
)
KINDS = ("direct", "coverage", "soft", "native")
KEYS = {"npu": "npu_reference", "fsr20": "fsr"}


def case(index):
    if index not in range(len(SIZES)):
        raise ValueError("unknown render index")
    w, h = SIZES[index]
    scene = ("forest", "town", "mix", "scrub")[index // 6]
    path = ("walk", "pan", "turn", "strafe", "cut", "rest", "stopgo", "walk")[
        (index * 3 + index // 6) % 8
    ]
    fps = (24, 30, 55, 38, 82, 117, 35)[index % 7]
    return SimpleNamespace(
        index=index,
        scene=scene + "_" + path,
        seed=129011 + 293 * index,
        size=f"{w}x{h}",
        w=w,
        h=h,
        fps=fps,
        frames=48 if path == "stopgo" else 36,
    )


def coordinates(w, h):
    """Centres in output pixels, before backing out the projection shift."""
    return np.meshgrid(
        (np.arange(w, dtype="f4") + 0.5) * OUTPUT[0] / w - 0.5,
        (np.arange(h, dtype="f4") + 0.5) * OUTPUT[1] / h - 0.5,
    )


def filtered(folder, c, kind, labels):
    import cv2

    ow, oh = OUTPUT
    u, v = coordinates(c.w, c.h)
    screen = np.memmap(folder / "screen.rgba", "u1", "r").reshape(c.frames, c.h, c.w, 4)
    source = "world.rgba" if kind == "soft" else "native.rgba"
    frames = np.memmap(folder / source, "u1", "r").reshape(c.frames, oh, ow, 4)
    kernel = (
        cv2.INTER_CUBIC if kind == "soft" or c.index % 3 == 2 else cv2.INTER_LANCZOS4
    )
    with (folder / "in.rgba").open("wb") as out:
        for ui, picture, (_, _, jx, jy) in zip(screen, frames, labels, strict=True):
            if kind == "soft":
                sigma = 0.35 + 0.28 * max(ow / c.w - 1, oh / c.h - 1)
                picture = cv2.GaussianBlur(
                    picture, (0, 0), sigma, borderType=cv2.BORDER_REPLICATE
                )
            # Reconstruct behind translucent strokes before applying the
            # same unjittered native HUD as in the direct render.
            x = u - np.float32(jx * ow / c.w)
            y = v - np.float32(jy * oh / c.h)
            pic = cv2.remap(picture, x, y, kernel, borderMode=cv2.BORDER_REPLICATE)
            composite(pic, ui).tofile(out)


def sources(folder, c, render):
    """Yield one pair of input and ledger paths at a time, reusing disk space."""
    import cv2

    cv2.setNumThreads(1)
    # Preserve the single reference outside its working directory.
    raster = folder / "raster"
    raster.mkdir()
    tex = raster / "tex"
    tex.mkdir()
    qualify.run(
        [sys.executable, "-c", pairs.PATCH, str(c.seed), pairs.TEXTURES, tex], folder
    )
    settings = SimpleNamespace(render=render, seeds={c.scene: c.seed})

    def draw(size, **kwargs):
        qualify.render(
            settings,
            c.scene,
            size,
            raster,
            output=OUTPUT,
            frames=c.frames,
            fps=c.fps,
            **kwargs,
        )
        for name in ("labels.txt", "in.rgba"):
            (raster / name).replace(folder / name)

    src, ledger = folder / "in.rgba", folder / "labels.txt"
    draw((c.w, c.h), truth=True, layers=True)
    for name in (*planes(raster, c.frames * OUTPUT[0] * OUTPUT[1]), "world.rgba", "screen.rgba"):
        (raster / name).replace(folder / name)
    draw(OUTPUT, hidden=True)
    src.replace(folder / "native.rgba")
    for mode in ("raw", "rgss"):
        jitter = mode == "rgss"
        draw((c.w, c.h), jitter=jitter)
        submitted = ledger.read_bytes()
        labels = np.loadtxt(ledger)
        if not jitter and (labels.shape != (c.frames, 4) or labels[:, 2:].any()):
            raise ValueError("unexpected projection shift")
        yield "direct", mode, src, ledger
        draw((2 * c.w, 2 * c.h), aa=True, jitter=jitter)
        if not np.array_equal(np.loadtxt(ledger), labels):
            raise ValueError("resolved coverage has a different phase")
        ledger.write_bytes(submitted)
        yield "coverage", mode, src, ledger
        for name in ("soft", "native"):
            filtered(folder, c, name, labels)
            yield name, mode, src, ledger


def score(folder, c, scorer, reference, output):
    ow, oh = OUTPUT
    report = json.loads(
        qualify.run(
            [scorer, folder, output, f"size={ow}x{oh}", "first=14"], folder
        ).stdout
    )
    raw = checked(reference, report)["all"]
    if raw["share"] != (c.frames - 14) * ow * oh:
        raise ValueError("incomplete scored interval")
    digest = video_scores.digest(output)
    video = video_scores.score(
        folder / "truth.rgba",
        output,
        ow,
        oh,
        c.fps,
        truth_sha256=reference["truth.rgba"],
        output_sha256=digest,
    )
    return [raw[k] for k in paired.HOST_FIELDS[:-1]] + [digest], [
        video[k] for k in video_scores.FIELDS
    ]


def sweep(args, c, folder):
    tests = {name: {} for name in KINDS}
    reference = None
    for kind, mode, src, ledger in sources(folder, c, args.render):
        if reference is None:
            reference = {
                k: video_scores.digest(folder / k)
                for k in planes(folder)
            }
        jitter = mode == "rgss"
        locks = c.frames - 7 if jitter else 0
        arms = {"full", "gpu", "npu", "previous"}
        if not jitter:
            arms.add("fsr20")
        rows = qualify.replay(
            args,
            folder,
            c.w,
            c.h,
            *OUTPUT,
            c.frames,
            partial(score, folder, c, args.scorer, reference),
            jitter=jitter,
            select=arms,
            full_chain=args.lab13,
            expected_locks=locks,
        )
        tests[kind][mode] = {
            "source": video_scores.digest(src),
            "labels": video_scores.digest(ledger),
            "locked": locks,
            "checked": c.frames - 13 if jitter else 0,
            "knots": video_scores.digest(folder / "knots"),
            "results": {KEYS.get(k, k): v[0] for k, v in rows.items()},
            "video": {KEYS.get(k, k): v[1] for k, v in rows.items()},
        }
    if any(video_scores.digest(folder / k) != value for k, value in reference.items()):
        raise ValueError("reference changed between inputs")
    return [
        {
            "group": name,
            "scene": c.scene,
            "seed": c.seed,
            "size": c.size,
            "frames": c.frames,
            "fps": c.fps,
            "reference": reference,
            "tests": group,
        }
        for name, group in tests.items()
    ]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    files = ("render", "scorer", "chain", "reference", "lab13", "previous")
    for name in files:
        parser.add_argument(name, type=Path)
    parser.add_argument("--index", type=int, choices=range(len(SIZES)))
    args = parser.parse_args()
    for key in files:
        setattr(args, key, getattr(args, key).resolve(strict=True))
    args.gpu = args.npu = 0
    args.npu_curves = args.curves = False
    args.grid_full = True
    data = {
        "first": 14,
        "output": "1280x720",
        "fields": paired.HOST_FIELDS,
        "video_fields": video_scores.FIELDS,
        "binaries": {k: video_scores.digest(getattr(args, k)) for k in files},
        "cases": [],
    }
    for i in range(len(SIZES)) if args.index is None else (args.index,):
        with tempfile.TemporaryDirectory() as td:
            data["cases"].extend(sweep(args, case(i), Path(td).resolve()))
    list(paired.cases(data, True))
    print(json.dumps(data, allow_nan=False, separators=(",", ":")))


if __name__ == "__main__":
    main()
