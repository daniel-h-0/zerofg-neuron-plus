"""Generate trajectories for the ZeroSR temporal filter with the offscreen Vulkan replay.

The labels, reference motion, and draw IDs are for training only. At inference
the filter sees just the compositor's estimated motion, range and history.
"""

import argparse
import os
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from contextlib import contextmanager
from pathlib import Path

import numpy as np
from readback import rotation

CLIPS = 240
FRAMES = 28
L = 12  # frames per training example
P = 16  # side in output pixels
RGSS = np.array([[-1, -3], [3, -1], [-3, 1], [1, 3]], np.float32) / 8


def scenario(index):
    """Training seeds are separate from the camera tests and the slider calibration."""
    seed = 70000 + index * 53
    rng = np.random.default_rng(seed)
    if index >= 180:
        # Add low contrast and soft surfaces during faster camera motions.
        w, h = ((1024, 576), (1280, 720), (1152, 648), (1360, 768))[index % 4]
        scale = (0.5, 0.565, 0.662, 0.6667, 0.713, 0.75, 0.88)[(index + index // 6) % 7]
        iw, ih = round(w * scale), round(h * scale)
        scene = ("scrub", "town", "mix", "forest")[(index // 3 + index // 11) % 4]
        seq = (
            "pan",
            "turn",
            "walk",
            "strafe",
            "stopgo",
            "walk",
            "turn",
            "cut",
            "rest",
        )[index % 9]
        fps = (22, 38, 50, 67, 92)[index % 5]
        return scene, seq, seed, w, h, iw, ih, fps
    seq = (
        "pan",
        "walk",
        "strafe",
        "turn",
        "rest",
        "stopgo",
        "cut",
        "pan",
        "walk",
        "turn",
        "strafe",
        "rest",
    )[index % 12]
    scene = "mix" if (index + index // 12) % 3 else "scrub"
    if index < 90:
        w, h = ((960, 540), (1280, 720), (1152, 648), (1600, 900))[index // 12 % 4]
        factors = (
            0.5,
            2 / 3,
            5 / 8,
            0.8,
            1 / 3,
            0.4,
            0.7421,
            0.956,
            2 / 3,
            0.5,
            0.485,
            0.69,
        )
        scale = factors[(index * 7 + index // 12 * 5) % len(factors)]
        iw = w if index % 16 == 15 else round(w * scale)
        ih = h if index % 16 == 11 else round(h * scale)
    else:
        w, h = ((1920, 1080), (1152, 648), (896, 504), (1360, 768))[index // 3 % 4]
        scale = rng.uniform(0.345, 0.985)
        iw, ih = round(w * scale), round(h * scale)
    fps = round(float(np.exp(rng.uniform(np.log(22), np.log(183)))))
    if seq == "pan" and index % 2:
        fps *= 3
    if seq == "stopgo" or (seq == "turn" and index % 3 == 0):
        fps = 30
    if index >= 126:
        scene = ("forest", "mix", "town", "scrub")[(index + index // 6) % 4]
        fps = (32, 60, 27, 42, 90, 50, 70)[(index + index // 12) % 7]
    return scene, seq, seed, w, h, iw, ih, fps


def mixed_hud(index):
    # The low-contrast group also cycles through five frame rates.
    # Rotate between groups so the screen class doesn't encode the rate.
    return ("fixed", "blink", "fixed", "shifted", "hidden")[(index + index // 5) % 5]


def sampling(index):
    if index >= 180:
        return ("direct", "cubic", "lanczos", "lanczos")[(index + index // 7) % 4]
    if index >= 126:
        return (
            "coverage",
            "direct",
            "cubic",
            "coverage",
            "direct",
            "coverage",
            "lanczos",
            "direct",
            "coverage",
        )[(index + index // 5) % 9]
    if index < 60:
        return "direct"
    if index < 90:
        if index % 3 == 0:
            return "coverage"
    elif index % 5 == 2:
        return "coverage"
    elif index % 5 != 3:
        return "direct"
    return "lanczos" if index % 2 else "cubic"


def offsets(labels, factor=1, count=FRAMES):
    """An offset in the double-size raster is halved by the box filter."""
    frames = np.arange(count)
    if (
        factor not in (1, 2)
        or labels.shape != (count, 4)
        or not np.array_equal(
            labels, np.column_stack((frames, frames % 4, RGSS[frames % 4] * factor))
        )
    ):
        raise ValueError("wrong frame, phase or projection offset")
    return labels[:, 2:].astype("f4") / factor


def motion(rows, labels):
    rows = [line.split() for line in rows.splitlines()]
    if len(rows) != len(labels) or any(
        len(row) not in (5, 8) or [int(row[0]), int(row[1])] != list(label[:2])
        for row, label in zip(rows, labels)
    ):
        raise ValueError("incomplete motion trace or out-of-order labels")
    # Rotation is estimated from the image. Discard a training window
    # that guessed wrong. Validation must still score those frames.
    return np.array([len(row) == 8 and rotation(row) == 0 for row in rows])


def composite(projected, screen):
    """Apply native, premultiplied UI after the world has been filtered."""
    if projected.shape != screen.shape or projected.shape[-1] != 4:
        raise ValueError("expected matching RGBA grids")
    alpha = screen[..., 3:].astype("u2")
    out = np.empty_like(projected)
    background = (projected[..., :3].astype("u2") * (255 - alpha) + 127) // 255
    out[..., :3] = np.minimum(background + screen[..., :3], 255)
    out[..., 3] = 255
    return out


def resampled(target, world, screen, coverage, labels, kind, sigma=0, gain=1):
    """Jitter the world only. screen already contains the requested HUD motion."""
    import cv2

    cv2.setNumThreads(1)
    _, h, w, _ = target.shape
    _, ih, iw, _ = screen.shape
    xy = np.mgrid[0:ih, 0:iw][::-1].astype("f4") + 0.5
    method = {"lanczos": cv2.INTER_LANCZOS4, "cubic": cv2.INTER_CUBIC}[kind]
    for gt, base, ui, a, (_, _, jx, jy) in zip(target, world, screen, coverage, labels, strict=True):
        # Keep the reference's original subpixel glyph coverage. A softer
        # world changes only the fraction that is still visible behind it.
        if sigma:
            blurred = cv2.GaussianBlur(base, (7, 7), sigma)
            diff = blurred[..., :3].astype("f4") - base[..., :3]
            gt[..., :3] = np.rint(gt[..., :3] + diff * (1 - a[..., None] / 255.)).clip(0, 255)
            base = blurred
        px = (xy[0] - jx) * (w / iw) - 0.5
        py = (xy[1] - jy) * (h / ih) - 0.5
        image = composite(cv2.remap(
            base, px.astype("f4"), py.astype("f4"), method, borderMode=cv2.BORDER_REPLICATE,
        ), ui)
        if gain != 1:
            for frame in (gt, image):
                frame[..., :3] = cv2.convertScaleAbs(frame[..., :3], alpha=gain, beta=(1-gain)*95)
        yield image


def record(index, folder, chain, render, hud="fixed", tail=0):
    from pairs import PATCH, TEXTURES
    from ratio import check_replay

    scene, seq, seed, w, h, iw, ih, fps = scenario(index)
    count = FRAMES + tail
    kind = sampling(index)
    separate = kind in ("lanczos", "cubic")
    tex = folder / "tex"
    tex.mkdir()
    subprocess.run([sys.executable, "-c", PATCH, str(seed), TEXTURES, tex], check=True)

    def draw(dest, factor):
        subprocess.run(
            [
                render,
                tex,
                dest,
                scene,
                seq,
                str(FRAMES),
                f"in={iw * factor}x{ih * factor}",
                f"out={w}x{h}",
                "pattern=rgss" if factor == 1 else "pattern=rgss2",
                f"seed={seed}",
                f"fps={fps}",
                "spp=36",
                f"truth={int(factor == 1)}",
                f"hud={hud}",
                f"layers={int(separate)}",
                *([f"tail={tail}"] if tail else []),
            ],
            check=True,
        )
        return np.loadtxt(dest / "labels.txt")

    def read(name, dtype, *shape):
        return np.memmap(folder / name, dtype, "c").reshape(count, *shape)

    labels = draw(folder, 1)
    delta = offsets(labels, count=count)
    target = read("truth.rgba", "u1", h, w, 4)
    src = folder / "in.rgba"
    sigma, gain = 0, 1
    if index >= 180:
        import cv2

        cv2.setNumThreads(1)
        sigma = (0.40, 0.51, 0.67, 0.81, 1.07)[(index // 2) % 5]
        gain = (0.37, 0.57, 0.82, 1.0)[(index // 4) % 4]

        if kind == "direct":
            frames = np.memmap(src, "u1", "r+").reshape(count, ih, iw, 4)
            for sequence in (target, frames):
                for im in sequence:
                    im[..., :3] = cv2.convertScaleAbs(im[..., :3], alpha=gain, beta=(1-gain)*95)
            frames.flush()
    if kind == "coverage":
        big = folder / "coverage"
        big.mkdir()
        offsets(draw(big, 2), 2, count)
        frames = read("coverage/in.rgba", "u1", 2 * ih, 2 * iw, 4)
        with src.open("wb") as stream:
            for im in frames:
                (
                    (
                        im[::2, ::2].astype("u2")
                        + im[1::2, ::2]
                        + im[::2, 1::2]
                        + im[1::2, 1::2]
                        + 2
                    )
                    // 4
                ).astype("u1").tofile(stream)
    elif separate:
        world = read("world.rgba", "u1", h, w, 4)
        screen = read("screen.rgba", "u1", ih, iw, 4)
        alpha = read("coverage.r8", "u1", h, w)
        with src.open("wb") as stream:
            for im in resampled(target, world, screen, alpha, labels, kind, sigma, gain):
                im.tofile(stream)

    picture = folder / "picture"
    result = subprocess.run(
        [
            chain,
            src,
            folder / "labels.txt",
            picture,
            f"size={iw}x{ih}",
            f"out={w}x{h}",
            "state=state",
            "grid=any",
            "sharp=.2",
            "temporal=1",
        ],
        cwd=folder,
        check=True,
        text=True,
        stdout=subprocess.PIPE,
    )
    check_replay(count, True, picture, w * h, result.stdout)
    valid = motion(result.stdout, labels)
    # chain_replay.c with state= writes four RGBA16F tile images, then
    # flow (RG16F), box (RGBA8) and base (RG16F) per 2x2 source cell.
    hw, hh = (iw + 1) // 2, (ih + 1) // 2
    tile_bytes = ((hw + 7) // 8) * ((hh + 7) // 8) * 32
    raw = read("state", "u1", tile_bytes + hw * hh * 12)
    planes = raw[:, tile_bytes:].reshape(count, 3, hh, hw, 4)
    return {
        "rgb": read("in.rgba", "u1", ih, iw, 4)[..., :3],
        "gt": target[..., :3],
        "ids": read("id.bin", "u1", h, w),
        "instances": read("instance.u32", "<u4", h, w),
        "coverage": read("coverage.r8", "u1", h, w),
        "truth": read("flow.bin", "f2", h, w, 2),
        "offset": delta,
        "flow": planes[:, 0].view("f2"),
        "box": planes[:, 1],
        "valid": valid,
    }


def has_window(valid):
    return len(valid) >= L and bool(np.any(np.convolve(valid, np.ones(L), "valid") == L))


@contextmanager
def qualified_record(index, chain, render, hud, tail):
    """Append to the same clip only if the ordinary prefix lacks a usable window."""
    with tempfile.TemporaryDirectory() as tmp:
        raw = record(index, Path(tmp), chain, render, hud)
        if not tail or has_window(raw["valid"]):
            yield raw
            return
        print(f"Clip {index}: no clean {L}-frame window in {FRAMES}, adding {tail}", flush=True)
        with tempfile.TemporaryDirectory() as extra:
            longer = record(index, Path(extra), chain, render, hud, tail)
            for name in ("offset", "valid", "rgb", "gt", "ids", "instances", "coverage", "truth"):
                if not all(np.array_equal(a, b) for a, b in zip(raw[name], longer[name][:FRAMES], strict=True)):
                    raise ValueError(f"extension changed {name} of clip {index}")
            if not has_window(longer["valid"]):
                raise ValueError(f"no clean {L}-frame window in extended clip {index}")
            yield longer


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    for name in ("output", "chain", "render", "gpu", "htp"):
        ap.add_argument(name, type=lambda p: Path(p).resolve())
    ap.add_argument("--first", type=int, default=0)
    ap.add_argument("--stop", type=int, default=CLIPS)
    ap.add_argument("--extend-unlocked", type=int, default=0,
                    help="append up to 64 frames if the same clip has no usable training window")
    ap.add_argument("--device", choices=("cpu", "cuda"), default="cpu")
    ap.add_argument("--hud", choices=("fixed", "shifted", "hidden", "blink", "mixed"), default="fixed")
    args = ap.parse_args()
    if not 0 <= args.extend_unlocked <= 64:
        ap.error("extension must be 0 to 64 frames")
    if not 0 <= args.first < args.stop <= CLIPS:
        ap.error(f"expected 0 <= first < stop <= {CLIPS}")
    sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "spatial"))
    import curve
    import htp
    import torch
    import train
    from trajectory_features import extract

    torch.set_num_threads(1)
    args.output.mkdir(exist_ok=True, parents=True)
    if args.htp.suffix == ".h":
        data = htp.read(args.htp)
        npu = train.Net(data["shape"], scale_terms=len(data["last"]))
        npu.load_state_dict({k: torch.from_numpy(data[k]) for k in npu.state_dict()})
    else:
        npu = curve.load(args.htp)
    nets = [curve.load(args.gpu).to(args.device), npu.to(args.device)]
    workers = 1 if args.device == "cuda" else int(os.environ.get("THOR_JOBS", "1"))

    def one(index):
        out = args.output / f"{index:03}.npy"
        if out.exists():
            raise FileExistsError(out)
        hud = mixed_hud(index) if args.hud == "mixed" else args.hud
        with qualified_record(index, args.chain, args.render, hud, args.extend_unlocked) as record_data:
            batch = extract(record_data, index + 222, nets, args.device)
        with out.with_suffix(".part").open("xb") as f:
            np.save(f, batch)
        out.with_suffix(".part").replace(out)
        print(out, sampling(index), batch.shape, flush=True)

    with ThreadPoolExecutor(workers) as pool:
        list(pool.map(one, range(args.first, args.stop)))


if __name__ == "__main__":
    main()
