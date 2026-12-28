"""Make registered single-sample or four-phase inputs from a game recording.

A recorded frame (in.rgba and burst.txt, see README) is taken for a picture of the scene and
sampled again at the requested size (default 852 x 480), with four-phase jitter of its own.
The recorded frame, moved back by its own jitter, is what it should
give back at 1280 x 720. STEP keeps every STEPth frame only, for faster motion.
--single samples the same picture with no fresh jitter. Both modes have identical truth.
--crop 1278x720 trims one column per side in registered coordinates. At 852x480 this
tests exactly 1.5x. Both the reference and input still sample the original frame once.
Writes RECORDING_rSTEP for smear.py and recorded.py. Explicit sizes add a _WxH suffix
before optional _toWxH and _single suffixes."""
import argparse
import multiprocessing as mp
import os
from concurrent.futures import ProcessPoolExecutor
from functools import partial
from pathlib import Path

import numpy as np

W, H, SW, SH, A = 1280, 720, 852, 480, 5
JITTER = [(-.125, -.375), (.375, -.125), (-.375, .125), (.125, .375)]


def crop_size(crop):
    if crop is None:
        return W, H
    if len(crop) != 2 or any(type(v) is not int for v in crop):
        raise ValueError("expected two integer crop dimensions")
    w, h = crop
    if not (0 < w <= W and 0 < h <= H) or (W - w) % 2 or (H - h) % 2:
        raise ValueError(f"expected a centered crop on whole pixels within {W}x{H}")
    return w, h


def parse_crop(text):
    return crop_size(tuple(map(int, text.split("x"))))


def dimensions(size, crop=None):
    ow, oh = crop_size(crop)
    if size is None:
        size = SW, SH
    if len(size) != 2 or any(type(v) is not int for v in size):
        raise ValueError("expected two integer dimensions")
    w, h = size
    if not (1 <= w <= ow and 1 <= h <= oh) or (w, h) == (ow, oh):
        raise ValueError(f"expected an enlargement to {ow}x{oh} without shrinking either axis")
    return w, h


def parse_size(text):
    return dimensions(tuple(map(int, text.split("x"))))


def taps(at, n):
    """Lanczos: which samples of a line of n each place reads, and how much of each."""
    i = np.floor(at).astype(int)[:, None] + np.arange(1 - A, A + 1)
    k = at[:, None] - i
    m = np.where(abs(k) < A, np.sinc(k) * np.sinc(k / A), 0)
    return np.clip(i, 0, n - 1), (m / m.sum(1, keepdims=True)).astype(np.float32)


def rows(p, t):
    i, m = t
    q = p[i[:, 0]] * m[:, 0, None]
    for j in range(1, 2 * A):
        q += p[i[:, j]] * m[:, j, None]
    return q


def sample(p, y, x):
    return np.clip(np.rint(rows(np.ascontiguousarray(rows(p, y).T), x).T), 0, 255)


def one(job, *, size=None, crop=None):
    w, h = dimensions(size, crop)
    ow, oh = crop_size(crop)
    x, y = (W - ow) // 2, (H - oh) // 2
    source, frame, had, phase = job
    c = np.array(np.memmap(source, np.uint8, 'r').reshape(-1, H, W, 4)[frame]).astype(np.float32)
    j = (0, 0) if phase is None else JITTER[phase]
    out = [np.full((oh, ow, 4), 255, np.uint8), np.full((h, w, 4), 255, np.uint8)]
    at = [(taps(np.arange(oh) + y + had[1], H), taps(np.arange(ow) + x + had[0], W)),
          (taps((np.arange(h) + .5 - j[1]) * oh / h - .5 + y + had[1], H),
           taps((np.arange(w) + .5 - j[0]) * ow / w - .5 + x + had[0], W))]
    for k in range(3):
        p = np.ascontiguousarray(c[..., k])
        for o, a in zip(out, at):
            o[..., k] = sample(p, *a)
    return [o.tobytes() for o in out]


def inputs(d, step, single):
    if step < 1:
        raise ValueError("expected a positive frame step")
    labels = [line.split() for line in (d / "burst.txt").read_text().splitlines()[1:]]
    source = d / "in.rgba"
    if not labels or source.stat().st_size != len(labels) * 4 * W * H:
        raise ValueError("recording and burst length disagree")
    jobs, rows = [], []
    for i, frame in enumerate(range(0, len(labels), step)):
        had = tuple(map(float, labels[frame][2:4]))
        if len(had) != 2 or not np.isfinite(had).all():
            raise ValueError(f"invalid projection on recorded frame {frame}")
        phase = i % 4
        jobs.append((source, frame, had, None if single else phase))
        x, y = (0, 0) if single else JITTER[phase]
        rows.append(f"{i} {phase} {x} {y}\n")
    return jobs, "".join(rows)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("recording", type=Path)
    parser.add_argument("step", type=int, nargs="?", default=1)
    parser.add_argument("--single", action="store_true")
    parser.add_argument("--size", type=parse_size, metavar="WxH")
    parser.add_argument("--crop", type=parse_crop, metavar="WxH")
    args = parser.parse_args()
    dimensions(args.size, args.crop)
    jobs, rows = inputs(args.recording, args.step, args.single)
    size = f"{args.size[0]}x{args.size[1]}" if args.size else ""
    suffix = f"_{size}" if size else ""
    if args.crop:
        crop = f"{args.crop[0]}x{args.crop[1]}"
        suffix += f"_to{crop}"
    out = Path(f"{args.recording}_r{args.step}{suffix}" + ("_single" if args.single else ""))
    out.mkdir(exist_ok=True)
    workers = int(os.environ.get("THOR_JOBS", "3"))
    with (ProcessPoolExecutor(workers, mp_context=mp.get_context("fork")) as pool,
          (out / "in.rgba").open("wb") as a, (out / "truth.rgba").open("wb") as b):
        for truth, seen in pool.map(partial(one, size=args.size, crop=args.crop), jobs):
            a.write(seen)
            b.write(truth)
    (out / "labels.txt").write_text(rows)
    if size:
        (out / "size.txt").write_text(size + "\n")
    if args.crop:
        (out / "crop.txt").write_text(crop + "\n")
    print(out, len(jobs))


if __name__ == "__main__":
    main()
