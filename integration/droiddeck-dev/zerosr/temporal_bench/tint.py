"""tint.py CHAIN_BIN STREAM [FIRST=4] [ROUNDS=16] : does a picture that stands still keep its colour?

Takes four frames of a recording, one a phase, and plays them over and over: nothing ever changes,
so nothing may drift. STREAM is a folder with in.rgba and labels.txt (render.cpp, or a recording of
a game: real footage is best, for a drift differs with the content). Prints how far the mean of the
last four pictures shown is from the mean of the four frames, in steps of 255, spatial and
accumulated: red, green, blue, and by blocks of the picture the least and most of green less magenta.

A GPU may turn a number into eight bits a sixteenth of a step low. Nobody sees that in one picture;
an accumulator that reads its own output sums it up, and more so at rest than in motion."""
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np

HERE, W, H = Path(__file__).resolve().parent, 1280, 720


def mean4(path, w, h):
    v = np.memmap(path, np.uint8, 'r').reshape(-1, h, w, 4)[-4:, ..., :3].astype(np.float32).mean(0)
    s = w // 16
    return v.reshape(h // s, s, 16, s, 3).mean((1, 3))


def main():
    exe, stream = Path(sys.argv[1]).resolve(), Path(sys.argv[2])
    first, rounds = (list(map(int, sys.argv[3:])) + [4, 16][len(sys.argv) - 3:])[:2]
    v = np.memmap(stream / 'in.rgba', np.uint8, 'r').reshape(-1, H, W, 4)[first:first + 4]
    labels = [x.split() for x in (stream / 'labels.txt').read_text().splitlines()][first:first + 4]
    with tempfile.TemporaryDirectory() as t:
        t = Path(t)
        with open(t / 'in.rgba', 'wb') as f:
            [f.write(v.tobytes()) for _ in range(rounds)]
        (t / 'labels.txt').write_text(''.join(f'{int(labels[0][0]) + 4 * r + k} {" ".join(labels[k][1:4])}\n' for r in range(rounds) for k in range(4)))
        game = mean4(t / 'in.rgba', W, H)
        print('the four frames', np.round(game.mean((0, 1)), 1))
        for name, extra in (('spatial', ['temporal=0']), ('accumulated', [])):
            subprocess.run([HERE / 'run_chain.sh', exe, t, t / 'out.rgba', 'grid=off', *extra], check=True, capture_output=True)
            d = mean4(t / 'out.rgba', W * 3 // 2, H * 3 // 2) - game
            m, g = d.mean((0, 1)), d @ [-.25, .5, -.25]
            print(f'{name:12} R {m[0]:+.2f}  G {m[1]:+.2f}  B {m[2]:+.2f}   blocks {g.min():+.2f} to {g.max():+.2f}')


main()
