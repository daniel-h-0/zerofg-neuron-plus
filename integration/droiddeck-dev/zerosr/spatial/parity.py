#!/usr/bin/env python3
"""Compare a Vulkan chain against the float CPU reference and the app's spatial route.

Use '-' as WORK to synthesize test inputs. Otherwise read a ratio.py town_walk corpus.
"""
import argparse
import subprocess
import tempfile
from pathlib import Path
import numpy as np
import torch
import curve
import export
import knots
import train


def pattern(w, h, seed):
    rng = np.random.default_rng(seed)
    y, x = np.mgrid[:h, :w]
    rgba = np.full((h, w, 4), 255, np.uint8)
    rgba[..., 0] = (x * 3 + 2*y) % 256
    rgba[..., 1] = np.clip(125 + 75*np.sin(.23*x + .13*y) + (x % 71 < 2)*70, 0, 255)
    rgba[..., 2] = rng.integers(10, 240, (h, w))
    rgba[:h//6, :, :3] = np.where((x[:h//6] + y[:h//6]) % 9 < 3, 235, 45)[..., None]
    rgba[h//6:h//4, :, :3] = [9, 191, 85]
    return rgba


def replay(chain, image, ow, oh, *settings, repeat=1):
    """Check every pixel on every repeat, including across fresh Vulkan processes."""
    if repeat < 1:
        raise ValueError("Need at least one frame")
    h, w = image.shape[:2]
    first = None
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        # Limit both scratch files to 32 frames even for a long stress test.
        for start in range(0, repeat, 32):
            count = min(32, repeat - start)
            with (work / 'in.rgba').open('wb') as stream:
                for _ in range(count):
                    image.tofile(stream)
            (work / 'labels.txt').write_text(''.join(f'{i} {i%4} 0 0\n' for i in range(count)))
            out = work / 'o.rgba'
            out.unlink(missing_ok=True)
            subprocess.run([chain, 'in.rgba', 'labels.txt', 'o.rgba', f'size={w}x{h}',
                            f'out={ow}x{oh}', *settings], cwd=tmp, check=True,
                           stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
            if out.stat().st_size != count * ow * oh * 4:
                raise ValueError("Wrong readback size")
            with out.open('rb') as stream:
                for i in range(count):
                    pixels = stream.read(ow * oh * 4)
                    if first is None:
                        first = pixels
                    elif pixels != first:
                        raise ValueError(f'{w}x{h} {settings} changed on identical input at frame {start+i}')
    return np.frombuffer(first, 'u1').reshape(oh, ow, 4)[..., :3].astype(float)


@torch.inference_mode()
def predict(net, lo, ow, oh, sharp):
    h, w = lo.shape[:2]
    qx, qy = w / ow, h / oh
    px, py = (((torch.arange(n) + .5) * q - .5)[None] for n, q in ((ow, qx), (oh, qy)))
    v = lo[..., :3].astype(np.float32) / 255
    y = torch.from_numpy(np.tensordot(v, train.LUMA, 1))
    res = net(y[None], px, py, qx, qy, sharp)
    if net.shape == export.CROSS:
        image = torch.from_numpy(v).permute(2, 0, 1)[None]
        out = knots.rgb(image, px, py, res, area=qx*qy)[0]
        return out.permute(1, 2, 0).clamp(0, 1).numpy() * 255
    out = [net.reconstruct(torch.from_numpy(v[..., c])[None], px, py, res)[0] for c in range(3)]
    return torch.stack(out, -1).clamp(0, 1).numpy() * 255


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('work')
    p.add_argument('chain', type=Path)
    p.add_argument('model', nargs='?', type=Path, default=export.HEADER)
    p.add_argument('--threads', type=int, default=2)
    p.add_argument('--repeat', type=int, default=1,
                   help="require byte-identical spatial readbacks from this many identical frames")
    a = p.parse_args()
    if min(a.repeat, a.threads) < 1:
        p.error('repeat and threads must be positive')
    torch.set_num_threads(a.threads)
    chain = a.chain.resolve()
    net = curve.load(a.model)
    bad = 0
    cases = [(round(h * 8 / 9) * 2, h, 1920, 1080, s) for h, s in
             [(396, 0), (540, 75), (720, 0), (726, 40), (1008, 100)]]
    if a.work == '-':
        cases.extend([(137, 83, 337, 191, 20), (133, 79, 133, 197, 20),
                      (80, 64, 640, 512, 60), (478, 318, 480, 320, 100)])
    for w, h, ow, oh, pct in cases:
        if a.work == '-':
            image = pattern(w, h, pct)
        else:
            src = Path(a.work) / 'town_walk' / str(h) / 'in.rgba'
            image = np.memmap(src, np.uint8, mode='r', shape=(4, h, w, 4))[3]
        gpu = replay(chain, image, ow, oh, f'stock=9:{pct}')
        app = replay(chain, image, ow, oh, 'grid=any', 'temporal=0', f'sharp={pct/100:.2f}', repeat=a.repeat)
        cpu = predict(net, image, ow, oh, pct/100)
        e = np.abs(gpu - cpu)
        diff = np.abs(app - gpu).max()
        p999 = np.percentile(e, 99.9)
        ok = p999 < 2.5 and e.mean() < .6 and not diff
        print(f'{w}x{h} → {ow}x{oh} slider {pct}, mean {e.mean():.3f}, '
              f'p99.9 {p999:.2f}, peak {e.max():.2f}, app peak {diff:g} {"ok" if ok else "DIFFERENT"}', flush=True)
        bad += not ok
    return int(bool(bad))


if __name__ == '__main__':
    raise SystemExit(main())
