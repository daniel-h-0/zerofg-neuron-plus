#!/usr/bin/env python3
"""Compare trained networks before any shader is written: curve.py RATIO_WORK NET.npz... [--heights ..]

Reads the forest and town that ratio.py rendered (never used in training), runs each network with float32 arithmetic and
prints error (RMS, luma levels), detail (projection of the output high-pass onto the reference high-pass) and the same for the plain base.
"""
import argparse, sys
from pathlib import Path
import numpy as np, torch
from torch.nn import functional as F
sys.path.insert(0, str(Path(__file__).resolve().parent)); import train

SEQS = ['forest_rest', 'forest_walk', 'forest_pan', 'town_rest', 'town_walk', 'town_turn']


def load(path):
    import export
    d = export.read(path) if Path(path).suffix == '.h' else np.load(path)
    net = train.Net(str(d['shape']), scale_terms=len(d['last']))
    net.load_state_dict({k: torch.from_numpy(d[k][:, :4] if k == 'last' and net.head == 'b4' else d[k])
                         for k in net.state_dict()})
    return net


def frame(path, w, h, f): return np.array(np.memmap(path, np.uint8, 'r', f * w * h * 4, (h, w, 4))[..., :3])


def blur(x):
    k = torch.tensor([1., 2, 1]) / 4; k = (k[:, None] * k)[None, None]
    for _ in range(2): x = F.conv2d(F.pad(x[None, None], (1,) * 4, 'replicate'), k)[0, 0]
    return x


def main():
    p = argparse.ArgumentParser(description=__doc__); p.add_argument('work', type=Path); p.add_argument('nets', nargs='+'); p.add_argument('--heights', nargs='*', type=int, default=[396, 480, 540, 612, 684, 720, 768, 864, 1008])
    p.add_argument('--frames', nargs='*', type=int, default=[20]); p.add_argument('--sharp', nargs='*', type=float, default=[0.]); p.add_argument('--threads', type=int, default=8); a = p.parse_args(); torch.set_num_threads(a.threads)
    nets = [(Path(n).stem + (f'/{s:g}' if s else ''), load(n), s) for n in a.nets for s in a.sharp]; W, H = 1920, 1080; rows = {}
    with torch.inference_mode():
        for h in a.heights:
            w = round(h * W / H / 2) * 2; tot = np.zeros((len(nets) + 1, 3)); qx, qy = w / W, h / H; px, py = ((torch.arange(n) + .5) * q - .5 for n, q in ((W, qx), (H, qy)))
            for s in SEQS:
                for f in a.frames:
                    lo, hi = frame(a.work / s / str(h) / 'in.rgba', w, h, f), frame(a.work / s / 'truth/truth.rgba', W, H, f)
                    y = torch.from_numpy(np.tensordot(lo, train.LUMA / 255, 1)); t = torch.from_numpy(np.tensordot(hi, train.LUMA, 1)); b = train.base(y[None], px[None], py[None])[0]; th = t - blur(t)
                    for i, n in enumerate([None] + nets):
                        if n:
                            _, net, sharp = n
                            inputs = y[None], px[None], py[None]
                            correction = net(*inputs, qx, qy, sharp)
                            o = net.reconstruct(*inputs, correction)[0]
                        else:
                            o = b
                        o = (o.clamp(0, 1) * 255).round()
                        tot[i] += [((o - t) ** 2).mean().sqrt(), ((o - blur(o)) * th).sum() / (th * th).sum(), 1]
            rows[h] = tot[:, :2] / tot[:, 2:]
    names = ['base'] + [n[0] for n in nets]
    for k, m in enumerate(('err', 'detail')):
        print(f'{m:9s}' + ''.join(f'{n[-14:]:>15s}' for n in names))
        for h, r in rows.items(): print(f'{h:4d} {H / h:4.2f}' + ''.join(f'{x:15.3f}' for x in r[:, k]))


if __name__ == '__main__': main()
