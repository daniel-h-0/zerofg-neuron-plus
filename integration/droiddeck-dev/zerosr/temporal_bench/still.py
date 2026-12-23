"""still.py ROOT CHAIN... : ten seconds of a still picture through each ROOT/bin/CHAIN.

The four phases of a resting scene come round again and again. An accumulator that only
corrects what its history got wrong grows sharper than the scene for as long as nothing
moves; the sequences of render.cpp are too short to show it. Prints, over time, the finest
texture (the truth's is given) and the error."""
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np

HERE, W, H, OW, OH, N = Path(__file__).resolve().parent, 1280, 720, 1920, 1080, 300


def fine(y):
    return (np.abs(y[:-1, :-1] + y[1:, 1:] - y[1:, :-1] - y[:-1, 1:]) / 4).mean()


def picture(path, f):
    return np.array(np.memmap(path, np.uint8, 'r').reshape(-1, OH, OW, 4)[f][..., :3]).astype(float)


def main():
    root, chains = Path(sys.argv[1]), sys.argv[2:]
    for name in ('town_rest', 'forest_rest'):
        q = root / 'seq' / name
        frames = np.memmap(q / 'in.rgba', np.uint8, 'r').reshape(-1, W * H * 4)
        labels = [l.split() for l in (q / 'labels.txt').read_text().splitlines()][40:44]
        assert [l[1] for l in labels] == ['0', '1', '2', '3']
        truth = picture(q / 'truth.rgba', 41)
        print(f'{name}: finest texture of the truth {fine(truth.mean(2)):.2f}')
        with tempfile.TemporaryDirectory(dir=root) as d:
            d = Path(d)
            with open(d / 'in.rgba', 'wb') as f:
                for i in range(N):
                    np.array(frames[40 + i % 4]).tofile(f)
            (d / 'labels.txt').write_text(''.join(f'{i} {i % 4} {labels[i % 4][2]} {labels[i % 4][3]}\n' for i in range(N)))
            for c in chains:
                subprocess.run([HERE / 'run_chain.sh', root / 'bin' / c, d, d / 'out.rgba'], check=True, capture_output=True)
                at = [(f, picture(d / 'out.rgba', f)) for f in (12, 25, 49, 81, 121, 201, 297)]
                print(f'  {c:12s}', ' '.join(f'{f}:{fine(p.mean(2)):.2f}/{np.abs(p - truth).mean():.2f}' for f, p in at), '(frame:texture/error)')


main()
