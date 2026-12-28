"""smear.py ROOT CHAIN... -- STREAM... : what motion costs real footage, against the true picture.

Runs each ROOT/bin/CHAIN, and the first of them as the spatial picture alone, over streams made
by real.py and prints
rms     error against the truth, 0-255
detail  high-pass picture projected on the truth's, as in score.py
smear   of the 40-pixel tiles with any detail, the per cent that keep clearly less of it (.12)
        than the spatial picture does, and by how much on average: what the temporal stage
        itself has lost. An average over the picture hides it, for elsewhere that stage gains
worst   the three frames with most of it: a whole picture lost for one frame shows here only"""
import multiprocessing as mp
import os
import subprocess
import sys
import tempfile
from concurrent.futures import ProcessPoolExecutor, ThreadPoolExecutor
from pathlib import Path

import numpy as np

HERE, LUMA = Path(__file__).resolve().parent, np.array([.25, .5, .25], np.float32)
JOBS = int(os.environ.get('THOR_JOBS', 10))


def luma(path, f):
    return np.array(np.memmap(path, np.uint8, 'r').reshape(-1, 720, 1280, 4)[f][..., :3]).astype(np.float32) @ LUMA


def tiles(e):
    return e.reshape(18, 40, 32, 40).mean((1, 3))


def fine(y):
    p = np.pad(y, 2, 'edge')
    return y - (p[:-4, 2:-2] + p[4:, 2:-2] + p[2:-2, :-4] + p[2:-2, 4:]) / 4


def one(job):
    truth, outs, f = job
    t = luma(truth, f)
    a = fine(t)
    return tiles(a * a), [(((y := luma(o, f)) - t) ** 2).mean() for o in outs], [tiles(a * fine(y)) for y in (luma(o, f) for o in outs)]


def main():
    k = sys.argv.index('--')
    root, chains, streams = Path(sys.argv[1]), sys.argv[2:k], [Path(s) for s in sys.argv[k + 1:]]
    arms = [('spatial', chains[0], ['temporal=0'])] + [(c, c, []) for c in chains]
    with tempfile.TemporaryDirectory(dir=root) as d, ProcessPoolExecutor(JOBS, mp_context=mp.get_context('fork')) as pool:
        def replay(job):
            s, (name, chain, more) = job
            subprocess.run([HERE / 'run_chain.sh', root / 'bin' / chain, s, Path(d) / s.name / f'{name}.rgba', 'size=852x480', 'out=1280x720', 'grid=lite', *more],
                           check=True, capture_output=True)
        with ThreadPoolExecutor(min(JOBS, 4)) as runs:
            list(runs.map(replay, [(s, a) for s in streams for a in arms]))
        for s in streams:
            n = (s / 'truth.rgba').stat().st_size // (1280 * 720 * 4)
            frames = range(n // 4, n)
            r = list(pool.map(one, [(s / 'truth.rgba', [Path(d) / s.name / f'{a[0]}.rgba' for a in arms], f) for f in frames]))
            has = np.array([x[0] for x in r])
            kept = np.array([x[2] for x in r]) / np.maximum(has, 1e-6)[:, None]
            for i, (name, *_) in enumerate(arms):
                less = kept[:, 0] - kept[:, i]
                bad = (has > 1) & (less > .12)
                each = 100 * bad.sum((1, 2)) / np.maximum((has > 1).sum((1, 2)), 1)
                print(f'{s.name:12s} {name:14s} rms {np.sqrt(np.mean([x[1][i] for x in r])):.2f}  detail {(kept[:, i] * has).sum() / has.sum():.3f}'
                      f'  smear {100 * bad.sum() / (has > 1).sum():5.2f} % by {less[bad].mean() if bad.any() else 0:.2f}'
                      f'  worst {" ".join(f"{frames[f]}:{each[f]:.0f}" for f in np.argsort(-each)[:3])}')


if __name__ == "__main__":
    main()
