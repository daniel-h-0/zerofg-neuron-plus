"""Recreate the small, paired RW1 wire packet with synthetic foreground and fixed UI."""
import argparse
import gzip
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

import numpy as np

from study import HERE, inputs, require
sys.path.insert(0, str(HERE.parents[6] / 'bench/resident/adaptive/foreground_study/joint'))
from reconstruct import check_order, coverage, digest, fixture  # noqa: E402

WORKER = 'b4e55be013dd308f3f7660fc39f1bebfb18d91857b20b5a8399a08e5bfe54351'


def draw(frame, h, tick, kind, version, phase=(0., 0.)):
    """Sample the moving foreground at the scene's jitter and the UI on the unshifted grid."""
    out = frame.copy()
    ih, iw, _ = out.shape
    w = h * 16 // 9
    require(kind in ('slats', 'blind', 'sweep', 'hurry', 'vertical', 'clean'), 'scene')
    z = np.zeros((ih, iw), 'u1')
    if kind == 'clean':
        return out, z
    time = tick - 8
    side = 1 - 2 * version
    ww, ht = w // 4, h * 2 // 3
    horizontal = time * (24 if kind == 'hurry' else 6) // 2
    vertical = (3 if version else -2) * time // 2
    if kind == 'vertical':
        horizontal, vertical = vertical, horizontal
    ox = w // 2 + side * (w // 10 + horizontal) - ww // 2
    oy = h // 6 + vertical
    if kind == 'sweep':
        ox += 31
        oy -= 11
    # Labels move projected positions, so the underlying world sample
    # is taken at the opposite offset in the source pixel grid.
    sx = ((np.arange(iw) + .5 - phase[0]) * w / iw).astype('i4')
    sy = ((np.arange(ih) + .5 - phase[1]) * h / ih).astype('i4')
    x0, x1 = np.searchsorted(sx, (ox, ox + ww))
    y0, y1 = np.searchsorted(sy, (oy, oy + ht))
    if x0 < x1 and y0 < y1:
        u, v = sx[x0:x1] - ox, sy[y0:y1, None] - oy
        period, width, delta, cross = 18, 3, v // 28, 119
        if kind in ('sweep', 'hurry'):
            period, width, delta, cross = 23, 4, -(v // 17), 96
        if kind == 'vertical':
            period, width, delta, cross = 19, 4, u // 20, 108
            v, u = u, v
        offset = (u + delta) % period
        body = (offset < 2 * width) | (v % cross < 8)
        if kind in ('sweep', 'vertical', 'hurry'):
            color = np.where((offset < width)[:, :, None], (185, 36, 71), (87, 188, 111))
        else:
            color = np.where(offset < width, 56, 208)[:, :, None] + np.array([0, 13, 26])
        block = out[y0:y1, x0:x1, :3]
        block[body] = color[body]
        z[y0:y1, x0:x1] = np.where(body, 2, 1)
    if kind != 'blind' or time <= 0:
        x, y = w // 2 + side * w // 10 - 115, h * 5 // 9
        px = ((np.arange(iw) + .5) * w / iw).astype('i4')
        py = ((np.arange(ih) + .5) * h / ih).astype('i4')
        x0, x1 = np.searchsorted(px, (x, x + 230))
        y0, y1 = np.searchsorted(py, (y, y + 65))
        u, v = px[x0:x1] - x, py[y0:y1, None] - y
        ink = ((u // 4 % 3 == 1) & (v // 6 % 4 <= 2)) | ((u + 3 * v) % 51 < 2)
        alpha = np.where(ink, 8, 5)[:, :, None]
        block = out[y0:y1, x0:x1, :3]
        color = np.where(ink[:, :, None], (220, 200, 180), (31, 54, 77))
        block[:] = (alpha * color + (8 - alpha) * block + 4) // 8
        z[y0:y1, x0:x1] = 6
    return out, z


def reconstruct(source, worker, h, kind, version, info, pin, temp):
    """Retain exactly ten warm samples. No target frames or IDs enter the worker."""
    require(digest(worker) == WORKER, 'RW1 build')
    w = h * 16 // 9
    iw, ih = map(int, info['size'].split('x'))
    raw = np.memmap(source / 'in.rgba', 'u1', 'r', shape=(24, ih, iw, 4))
    labels = source / 'labels.txt'
    low = temp / 'in.rgba'
    full = temp / 'out.rgba'
    result = temp / 'real.rgba'
    with low.open('xb') as f:
        for t, label in enumerate(labels.read_text().splitlines()):
            i, slot, px, py = map(float, label.split())
            require(t == i and slot == t % 4, 'phase')
            f.write(draw(raw[t], h, 2 * (t - 14), kind, version, (px, py))[0])
    require(digest(low) == pin['input'], 'source samples')
    flags = [f'size={info["size"]}', f'out={w}x{h}', 'temporal=1', 'grid=any', 'sharp=0', 'ms=17']
    run = subprocess.run([worker, low, labels, full, *flags], cwd=temp, check=True, capture_output=True, text=True)
    check_order(labels.read_text(), run.stdout, True)
    counters = coverage(run.stdout, run.stderr, info['frames'], True)
    require('post_motion=1\n' in run.stderr and counters == pin['coverage'], 'post motion')
    require(full.stat().st_size == 24 * h * w * 4 and digest(worker) == WORKER, 'output')
    with full.open('rb') as f, result.open('xb') as saved:
        f.seek(14 * h * w * 4)
        shutil.copyfileobj(f, saved)
    return result


def packet(sources, worker, retained, h, out):
    hashes = inputs()
    provenance = json.loads((HERE / f'clip-{h}.json').read_text())
    scenes = provenance['scenes']
    w = h * 16 // 9
    wire = out / f'clip-{h}.gz'
    with wire.open('xb') as f, gzip.GzipFile(filename='', mode='wb', fileobj=f, compresslevel=2, mtime=0) as dst:
        dst.write(struct.pack('<3I', 20261227, h, len(scenes)))
        for name, pin in scenes.items():
            scene, kind, v, model = name.split('_')
            source = sources / f'{scene}-{h}'
            info = fixture(source)
            require(digest(source / 'manifest.json') == pin['source'], 'input scene')
            require((info['warm'], info['frames'], info['rate'], model) == (14, 24, 2, 'rw1'), 'cadence')
            version = int(v)
            dst.write(struct.pack('<28s4I', name.encode(), *pin['crop']))
            with tempfile.TemporaryDirectory(dir=out) as temp:
                if retained:
                    result = retained / f'rw1-{scene}-{h}-{kind}-{v}/real.rgba'
                else:
                    result = reconstruct(source, worker, h, kind, version, info, pin, Path(temp))
                require(digest(result) == pin['sample'], 'RW1 output')
                x = np.memmap(result, 'u1', 'r', shape=(10, h, w, 4))
                for i, frame in enumerate(x[:7]):
                    require(frame[:, :, 3].min() == 255 and zlib.crc32(frame) == pin['frames'][i], 'sample')
                    dst.write(frame[:, :, :3].tobytes())
                del frame, x
            y = np.memmap(source / 'truth.rgba', 'u1', 'r', shape=(len(info['ticks']), h, w, 4))
            left, top, right, bottom = pin['crop']
            for k in range(1, 12):
                target, region = draw(y[info['ticks'].index(28 + k)], h, k, kind, version)
                target[:, :, 3] = region
                buf = target[top:bottom, left:right].tobytes()
                require(zlib.crc32(buf) == pin['targets'][k - 1], 'target')
                dst.write(buf)
    require(digest(wire) == hashes[wire.name] == provenance['packet'], 'wire format')
    print(digest(wire), wire)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('sources', type=lambda p: Path(p).resolve())
    parser.add_argument('out', type=lambda p: Path(p).resolve())
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument('--retained', type=lambda p: Path(p).resolve())
    group.add_argument('--worker', type=lambda p: Path(p).resolve())
    args = parser.parse_args()
    if args.worker:
        driver = os.environ.get('VK_DRIVER_FILES', '')
        require(Path(driver).name.startswith('lvp_icd.') and ':' not in driver
                and driver == os.environ.get('VK_ICD_FILENAMES'), 'select the saved software Vulkan setup')
    args.out.mkdir(parents=True)
    for size in (720, 1080):
        packet(args.sources, args.worker, args.retained, size, args.out)
