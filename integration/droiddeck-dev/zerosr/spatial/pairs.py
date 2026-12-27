#!/usr/bin/env python3
"""Training pictures for the spatial network: pairs.py OUT RENDER [--seeds 24] [--frames 10] [--sizes 5]

Every seed is another random scene (a "mix" of terrain and props, or dense "scrub") with its own drawn textures and a new camera in every frame.
One truth (64 samples a pixel, 1920 x 1080) and a few internal sizes at any ratio from 1.02 to 3.6, some with other ratios
across and down, some smoothed as a game's own anti-aliasing would. No game picture is used, and neither are the forest and
town that ratio.py measures. Writes OUT/SEED.npz: truth and in0.. as RGB bytes, frames x rows x columns x 3.
"""
import argparse, os, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import numpy as np

TEXTURES = Path(__file__).resolve().parents[1] / 'temporal_bench/textures.py'
PATCH = 'import numpy as n,runpy,sys; r=n.random.default_rng; k=int(sys.argv.pop(1)); n.random.default_rng=lambda s=0:r(s+1000*k); sys.argv.pop(0); runpy.run_path(sys.argv[0],run_name="__main__")'
OUT = (1920, 1080)


def one(out, render, tex, seed, frames, sizes, scene="mix"):
    rng = np.random.default_rng(seed); done = {}
    with tempfile.TemporaryDirectory(dir=out) as t:
        def shot(size, truth):
            subprocess.run([render, tex, t, scene, 'tour', str(frames), f'seed={seed}', f'in={size[0]}x{size[1]}', 'pattern=off', f'truth={int(truth)}', 'wind=0'], check=True, capture_output=True)
            read = lambda n, s: np.fromfile(Path(t) / n, np.uint8).reshape(frames, s[1], s[0], 4)[..., :3].copy()
            return read('in.rgba', size), read('truth.rgba', OUT) if truth else None
        for i in range(sizes):
            zoom = float(np.exp(rng.uniform(np.log(1.02), np.log(3.6)))); other = zoom * rng.uniform(.75, 1.33) if rng.random() < .15 else zoom
            size = [max(256, round(OUT[0] / zoom)), max(200, round(OUT[1] / other))]
            if i % 5 == 4:  # a game that smooths its own edges
                big, truth = shot([2 * s for s in size], i == 0); f = big.astype(np.uint16)
                small = ((f[:, ::2, ::2] + f[:, 1::2, ::2] + f[:, ::2, 1::2] + f[:, 1::2, 1::2] + 2) // 4).astype(np.uint8)
            else: small, truth = shot(size, i == 0)
            done[f'in{i}'] = small
            if i == 0: done['truth'] = truth
    np.savez(out / f'{seed}.npz', **done)


def main():
    p = argparse.ArgumentParser(description=__doc__); p.add_argument('out', type=Path); p.add_argument('render')
    p.add_argument('--first', type=int, default=100); p.add_argument('--seeds', type=int, default=24); p.add_argument('--frames', type=int, default=10); p.add_argument('--sizes', type=int, default=5); p.add_argument('--jobs', type=int, default=int(os.environ.get('THOR_JOBS', 4)))
    p.add_argument("--scene", choices=("mix", "scrub"), default="mix")
    a = p.parse_args(); a.out.mkdir(parents=True, exist_ok=True); render = str(Path(a.render).resolve())
    def run(seed):
        tex = a.out / f'tex{seed % 6}'
        one(a.out, render, tex, seed, a.frames, a.sizes, a.scene)
    def draw(k):
        tex = a.out / f'tex{k}'
        if not tex.exists(): tex.mkdir(); subprocess.run([sys.executable, '-c', PATCH, str(k + (75 if a.scene == "scrub" else 1)), str(TEXTURES), str(tex)], check=True, capture_output=True)
    with ThreadPoolExecutor(min(6, int(os.environ.get('THOR_JOBS', 6)))) as ex: list(ex.map(draw, range(6)))
    with ThreadPoolExecutor(a.jobs) as ex: list(ex.map(run, range(a.first, a.first + a.seeds)))


if __name__ == '__main__': main()
