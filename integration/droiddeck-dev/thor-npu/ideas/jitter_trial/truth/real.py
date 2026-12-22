"""real.py RECORDING [STEP] : a stream of real footage whose right answer is known.

A recorded frame (in.rgba and burst.txt, see README) is taken for a picture of the scene and
sampled again at 852 x 480, with a four-phase jitter of its own: what a chain that upscales
1.5 times gets to see. The recorded frame, moved back by its own jitter, is what it should
give back at 1280 x 720. STEP keeps every STEPth frame only, for faster motion.
Writes RECORDING_rSTEP/{in.rgba, truth.rgba, labels.txt}, for smear.py."""
import multiprocessing as mp
import sys
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import numpy as np

W, H, SW, SH, A = 1280, 720, 852, 480, 5
JITTER = [(-.125, -.375), (.375, -.125), (-.375, .125), (.125, .375)]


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


def one(job):
    source, frame, had, phase = job
    c = np.array(np.memmap(source, np.uint8, 'r').reshape(-1, H, W, 4)[frame]).astype(np.float32)
    j = JITTER[phase]
    out = [np.full((H, W, 4), 255, np.uint8), np.full((SH, SW, 4), 255, np.uint8)]
    at = [(taps(np.arange(H) + had[1], H), taps(np.arange(W) + had[0], W)),
          (taps((np.arange(SH) + .5 - j[1]) * H / SH - .5 + had[1], H), taps((np.arange(SW) + .5 - j[0]) * W / SW - .5 + had[0], W))]
    for k in range(3):
        p = np.ascontiguousarray(c[..., k])
        for o, a in zip(out, at):
            o[..., k] = sample(p, *a)
    return [o.tobytes() for o in out]


def main():
    d, step = Path(sys.argv[1]), int(sys.argv[2]) if len(sys.argv) > 2 else 1
    labels = [l.split() for l in (d / 'burst.txt').read_text().splitlines()[1:]]
    out = Path(f'{d}_r{step}')
    out.mkdir(exist_ok=True)
    jobs = [(d / 'in.rgba', f, (float(labels[f][2]), float(labels[f][3])), k & 3) for k, f in enumerate(range(0, len(labels), step))]
    with ProcessPoolExecutor(3, mp_context=mp.get_context('fork')) as pool, open(out / 'in.rgba', 'wb') as a, open(out / 'truth.rgba', 'wb') as b:
        for truth, seen in pool.map(one, jobs):
            a.write(seen)
            b.write(truth)
    (out / 'labels.txt').write_text(''.join(f'{k} {k & 3} {JITTER[k & 3][0]} {JITTER[k & 3][1]}\n' for k in range(len(jobs))))
    print(out, len(jobs))


main()
