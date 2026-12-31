"""Registered stills and pans on the verified Sintel validation patches.

Sintel © copyright Blender Foundation | www.sintel.org | CC BY 3.0.
Uses no game footage and writes no pictures outside a temporary folder.
Simulated camera motion moves all samples together. Keep a twelve-pixel
margin around the interior of every piece and follow it while scoring.
"""

import argparse
import hashlib
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np
import readback
import real

_paths = sys.path.copy()
here = Path(__file__).resolve().parent
sys.path.insert(0, str(here.parent / "spatial"))
try:
    import qualify
finally:
    sys.path[:] = _paths

VALIDATION = "b45a0445bb5957b18c83a88fadc036d2726aefb921f684dd203f2ac6b916e05f"


def load_validation(bank):
    # The numerical audit does not require the historical trainer.
    sys.path.insert(
        0,
        str(
            os.environ.get(
                "ZEROSR_ROOT", Path(__file__).resolve().parents[5] / "ZeroSR"
            )
        ),
    )
    try:
        from networks import sintel
    finally:
        sys.path.pop(0)
    if sintel.SPLITS["val"][3] != VALIDATION:
        raise ValueError("unexpected split")
    return sintel.load(bank, "val")


FRAMES = 32
STATIC = 20
FIRST = 12
SHEETS = 9
OUTPUT = (1920, 1080)
ROWS, COLS = 12, 16
HEIGHT, WIDTH = 84, 96
EDGE = 12
LEFT, TOP = (OUTPUT[0] - COLS * WIDTH) // 2, (OUTPUT[1] - ROWS * HEIGHT) // 2
OFFSETS = real.JITTER


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def source(tile_set, number):
    if (
        tile_set.shape != (SHEETS * ROWS * COLS, 1, 192, 192)
        or tile_set.dtype != np.uint8
    ):
        raise ValueError("expected 1728 luminance crops")
    first = number * ROWS * COLS
    sheet = tile_set[first : first + ROWS * COLS, 0, 12:-12, :].reshape(
        ROWS, COLS, 2 * HEIGHT, 2 * WIDTH
    )
    center = sheet.transpose(0, 2, 1, 3).reshape(ROWS * 2 * HEIGHT, COLS * 2 * WIDTH)
    full = np.pad(center, ((2 * TOP,) * 2, (2 * LEFT,) * 2), mode="symmetric")
    return np.ascontiguousarray(full)


def sample_axis(y, side, span, displacement):
    # Integrate rectangular footprints against a piecewise constant,
    # high-resolution signal. Identical precision for all eight offsets.
    offset = 0.5 * (side - span) - displacement
    lo = int(np.floor(offset))
    frac = offset - lo
    idx = np.arange(0, len(y), side) + lo

    def take(i):
        return y[np.clip(idx + i, 0, len(y) - 1)]

    z = take(0).astype("f4")
    if frac:
        z += frac * (take(span) - z)
    for i in range(1, span):
        z += take(i)
    return z


def sample(sheet, side, span, tx=0, ty=0):
    if (
        side not in (2, 3, 4)
        or not 1 <= span <= side
        or sheet.ndim != 2
        or any(n % side for n in sheet.shape)
    ):
        raise ValueError("unexpected sampling footprint")
    x = sample_axis(sheet, side, span, ty)
    v = sample_axis(x.T, side, span, tx).T
    return np.ascontiguousarray(np.rint(v / (span * span)), dtype=np.uint8)


def sharp_sample(sheet, size, x, y):
    """Sample one high-resolution texel per axis at each input pixel center.

    At 1280x720 this is the original side=3, span=1 footprint. Keep
    displacement in output pixels and camera jitter in input pixels.
    """

    def axis(values, count, offset):
        p = (np.arange(count) + 0.5) * (len(values) / count) - 0.5 - offset
        lower = np.floor(p).astype(int)
        fraction = (p - lower).astype("f4")[:, None]
        a = values[lower.clip(0, len(values) - 1)].astype("f4")
        b = values[(lower + 1).clip(0, len(values) - 1)]
        return a + fraction * (b - a)

    w, h = size
    z = axis(axis(sheet, h, y).T, w, x).T
    return np.ascontiguousarray(np.rint(z), dtype=np.uint8)


def travel(number, i):
    # One displayed pixel per frame after twenty stationary frames.
    return max(0, i - STATIC + 1) * (1 if number % 2 == 0 else -1)


def area_sample(sheet, size, covered, x, y):
    """Reproduce the variable pixel footprints of the small ratio controls."""
    w, h = size
    side = sheet.shape[0] // h
    if side in (3, 4) and sheet.shape == (h * side, w * side):
        return sample(sheet, side, side if covered else side - 2, x, y)

    def axis(values, count, offset):
        scale = len(values) / count
        center = (np.arange(count) + 0.5) * scale - offset
        width = scale if covered else max(scale - 2.0, 1.0)
        start = center - width * 0.5
        index = np.floor(start).astype(int)[:, None] + np.arange(
            int(np.ceil(width)) + 1
        )
        weights = np.maximum(
            0.0,
            np.minimum(index + 1, center[:, None] + width * 0.5)
            - np.maximum(index, start[:, None]),
        )
        if np.max(abs(weights.sum(1) - width)) > 1.0e-6:
            raise ValueError("incomplete pixel footprint")
        pixels = values[index.clip(0, len(values) - 1)].astype("f4")
        return np.einsum(
            "ijk,ij->ik", pixels, (weights / width).astype("f4"), optimize=False
        )

    z = axis(axis(sheet, h, y).T, w, x).T
    return np.ascontiguousarray(np.rint(z).clip(0, 255), dtype="u1")


def paint(
    sheet,
    index,
    side,
    covered,
    jitter,
    directory,
    worker,
    *,
    trajectory=None,
    pictures=None,
    input_size=None,
    resolution=None,
    area=False,
):
    # Keep the original ledger when a later picture arrives under an
    # earlier label. Only the sampled content and worker replies advance.
    output = OUTPUT if resolution is None else resolution
    if pictures is not None and (len(pictures) != FRAMES or trajectory is None):
        raise ValueError("picture order needs a trajectory per arrival")
    if area and input_size is None:
        raise ValueError("area sampling requires explicit dimensions")
    if input_size is not None and (
        ((covered or pictures is not None) and not area)
        or trajectory is None
        or sheet.shape != (2 * output[1], 2 * output[0])
    ):
        raise ValueError("explicit input size needs a sharp pan with a matching sheet")
    span = side if covered else side - 2
    w, h = (2 * v // side for v in output) if input_size is None else input_size
    source_file = directory / "input"
    mono_file = directory / "luma"
    ledger = directory / "labels"
    cache = {}
    labels = []
    rgba = np.full((h, w, 4), 255, "u1")
    with source_file.open("wb") as out, mono_file.open("wb") as mono:
        for i in range(FRAMES):
            dx, dy = OFFSETS[i % 4] if jitter else (0, 0)
            if trajectory is None:
                shift = 2 * travel(index, i) + side * dx, side * dy
            else:
                # Position in output pixels, before the camera jitter.
                x, y = trajectory[i]
                a, b = (
                    OFFSETS[pictures[i] % 4]
                    if jitter and pictures is not None
                    else (dx, dy)
                )
                if input_size is None:
                    shift = 2 * x + side * a, 2 * y + side * b
                else:
                    shift = (
                        2 * x + sheet.shape[1] / w * a,
                        2 * y + sheet.shape[0] / h * b,
                    )
            if shift not in cache:
                cache[shift] = (
                    sample(sheet, side, span, *shift)
                    if input_size is None
                    else area_sample(sheet, input_size, covered, *shift)
                    if area
                    else sharp_sample(sheet, input_size, *shift)
                )
            y = cache[shift]
            rgba[:, :, :3] = y[:, :, None]
            if not np.array_equal(y, qualify.luma(rgba)):
                raise ValueError("grayscale transport mismatch")
            rgba.tofile(out)
            y.tofile(mono)
            labels.append(f"{i} {i % 4} {dx} {dy}\n")
    ledger.write_text("".join(labels))
    record = {"input": digest(source_file), "labels": digest(ledger)}
    if worker:
        with mono_file.open("rb") as mono, (directory / "replies").open("wb") as out:
            subprocess.run(
                [worker.resolve(), str(w), str(h), *map(str, output), "0"],
                stdin=mono,
                stdout=out,
                check=True,
                cwd=directory,
            )
        if (directory / "replies").stat().st_size != FRAMES * w * h * 4:
            raise ValueError("missing integer replies")
        record["replies"] = digest(directory / "replies")
    return record


def patches(y, x):
    region = y[TOP : TOP + ROWS * HEIGHT, LEFT + x : LEFT + x + COLS * WIDTH]
    return region.reshape(ROWS, HEIGHT, COLS, WIDTH).transpose(0, 2, 1, 3)


def interior(y):
    return y[..., EDGE:-EDGE, EDGE:-EDGE]


def fine(y):
    k = EDGE
    x = slice(k, -k)
    return interior(y) - 0.25 * (
        y[..., k - 1 : -k - 1, x]
        + y[..., k + 1 : -k + 1, x]
        + y[..., x, k - 1 : -k - 1]
        + y[..., x, k + 1 : -k + 1]
    )


def score(file, truth, index):
    images = np.memmap(file, "u1", "r").reshape(FRAMES, OUTPUT[1], OUTPUT[0], 4)
    target = patches(truth, 0).astype("f4")
    contrast = fine(target)
    rows = []
    previous = None
    for i in range(FIRST - 1, FRAMES):
        img = patches(
            images[i, :, :, :3].astype("f4") @ np.array([0.25, 0.5, 0.25], "f4"),
            travel(index, i),
        )
        delta = interior(img - target)
        if previous is not None:
            z = fine(img)
            sequence = (
                delta**2,
                (delta - previous) ** 2,
                (z - contrast) ** 2,
                contrast**2,
                contrast * z,
                z**2,
            )
            rows.append([float(s.mean(dtype="f8")) for s in sequence])
        previous = delta
    return rows


def run(
    exe,
    temp,
    side,
    jitter,
    kind,
    *,
    count=None,
    resolution=None,
    input_size=None,
    history=False,
):
    count = FRAMES if count is None else count
    output = OUTPUT if resolution is None else resolution
    w, h = (2 * v // side for v in output) if input_size is None else input_size
    if kind not in ("full", "gpu", "worker", "matched", "specialist"):
        raise ValueError("unknown replay route")
    # The matched executable reads the original specialist corrections
    # through the current filter, including its zero sharpening on single.
    mode = "grid=full" if kind in ("full", "matched") else "grid=any"
    if kind == "worker":
        mode = ("acc_knots=" if jitter else "knots=") + str(temp / "replies")
    elif kind == "specialist":
        mode = ("acc_residuals=" if jitter else "residuals=") + str(temp / "residuals")
    cmd = [
        exe.resolve(),
        temp / "input",
        temp / "labels",
        temp / "output",
        f"size={w}x{h}",
        f"out={output[0]}x{output[1]}",
        "sharp=" + ("0.20" if jitter or kind == "full" else "0"),
        f"temporal={int(jitter)}",
        mode,
    ]
    if history:
        saved = temp / "history"
        if saved.exists() or saved.is_symlink():
            raise FileExistsError(saved)
        cmd.append(f"history={saved}")
    result = qualify.run(cmd, temp)
    ledger = (temp / "labels").read_text()
    qualify.check_order(ledger, result.stdout, False)
    locked = qualify.check_replay(
        count, jitter, temp / "output", output[0] * output[1], result.stdout
    )
    if locked != (count - 7 if jitter else 0):
        raise ValueError("wrong lock interval")
    if (
        f"Grid dispatches or matched responses: {count}"
        not in result.stderr.splitlines()
    ):
        raise ValueError("missing dispatches")
    packet = {"worker": "knot", "specialist": "residual"}.get(kind)
    if (
        packet
        and f"Replayed {count} aligned {packet} frames. Timings exclude inference."
        not in result.stderr.splitlines()
    ):
        raise ValueError("different response order")
    if not jitter:
        return ""
    return "".join(
        str(readback.rotation(line.split())) for line in result.stdout.splitlines()[7:]
    )


def trial(sheet, index, side, covered, jitter, arms, worker):
    truth = sample(sheet, 2, 2)
    results = {}
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp).resolve()
        inputs = paint(sheet, index, side, covered, jitter, folder, worker)
        for tag, (exe, kind) in arms.items():
            phase = run(exe, folder, side, jitter, kind)
            output = folder / "output"
            results[tag] = {
                "phase": phase,
                "picture": digest(output),
                "metrics": score(output, truth, index),
            }
    return {
        "source": hashlib.sha256(sheet).hexdigest(),
        "truth": hashlib.sha256(truth).hexdigest(),
        "inputs": inputs,
        "results": results,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for k in ("bank", "out", "full", "current", "worker"):
        parser.add_argument(k, type=Path)
    parser.add_argument("--sheet", type=int, choices=range(SHEETS))
    parser.add_argument("--side", type=int, choices=(3, 4))
    parser.add_argument(
        "--repeat",
        action="store_true",
        help="replay the 1.5x Full series again in a separate output folder",
    )
    opts = parser.parse_args()
    a = load_validation(opts.bank)
    files = {
        name: digest(getattr(opts, name)) for name in ("full", "current", "worker")
    }
    arms = {
        "full": (opts.full, "full"),
        "gpu": (opts.current, "gpu"),
        "npu": (opts.current, "worker"),
    }
    if opts.repeat:
        if opts.side not in (None, 3):
            raise ValueError("1.5x control expected")
        opts.side = 3
        arms = {"repeat": (opts.full, "full")}
    opts.out.mkdir(exist_ok=True, parents=True)
    for number in range(SHEETS):
        if opts.sheet is not None and number != opts.sheet:
            continue
        sheet = source(a, number)
        for side in (4, 3):
            if opts.side and side != opts.side:
                continue
            for covered in (False, True):
                for jitter in (False, True):
                    key = f"{number}-{side}-{int(covered)}-{int(jitter)}"
                    path = opts.out / (
                        ("again-" if opts.repeat else "") + key + ".json"
                    )
                    if path.exists():
                        old = json.loads(path.read_bytes())
                        if old["files"] != files or old["case"] != [
                            number,
                            side,
                            covered,
                            jitter,
                        ]:
                            raise ValueError("changed build")
                        continue
                    obj = trial(
                        sheet,
                        number,
                        side,
                        covered,
                        jitter,
                        arms,
                        None if opts.repeat else opts.worker,
                    )
                    obj.update(files=files, case=[number, side, covered, jitter])
                    temp = path.with_suffix(".part")
                    temp.write_text(
                        json.dumps(obj, allow_nan=False, separators=(",", ":"))
                    )
                    temp.replace(path)
                    print(
                        key,
                        *[
                            (name, sum(c != "0" for c in v["phase"]))
                            for name, v in obj["results"].items()
                        ],
                        flush=True,
                    )


if __name__ == "__main__":
    main()
