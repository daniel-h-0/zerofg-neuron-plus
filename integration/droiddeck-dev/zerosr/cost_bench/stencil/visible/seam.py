"""Evaluate Neuron+ edge-taper controls on exact paired GPU outputs, after quantization."""
import argparse
import hashlib
import json
from pathlib import Path
import sys

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
from rim_replay import recordings, renderer, require

EXPECTED = '477a742d83146a6e2a3b749b66dd4a8ecfd190497ec17e71027fadfc38dc17b8'
SHAPE = (720, 1280)
METHODS = ('hard', 'fade', 'border', 'smooth', 'quarter', 'half', 'three', 'rim', 'linear')


def sparse(before, after, truth):
    """Keep the union across phases and its immediate neighbors for gradients."""
    mask = np.any(before[..., :3] != after[..., :3], axis=(0, 3))
    if not mask.any():
        return None
    expanded = mask.copy()
    expanded[:-1] |= mask[1:]
    expanded[1:] |= mask[:-1]
    expanded[:, :-1] |= mask[:, 1:]
    expanded[:, 1:] |= mask[:, :-1]
    index = np.flatnonzero(expanded).astype(np.int32)
    data = np.stack([f.reshape(len(truth), -1, 4)[:, index, :3] for f in (before, after, truth)])
    return index, data


def neighbors(index, shape):
    h, w = shape
    # Repeat the border pixel at the physical screen edge. Missing outer
    # ring neighbors are never used as centers of changed pixels.
    x, y = index % w, index // w
    raw = np.stack([index - (x > 0), index + (x + 1 < w),
                    index - w * (y > 0), index + w * (y + 1 < h)], 1)
    near = np.minimum(np.searchsorted(index, raw), index.size - 1)
    return np.where(index[near] == raw, near, np.arange(len(index))[:, None])


def weights(mask, near):
    # Retain 4/8, 3/8, 2/8 and 1/8 of the original in successive layers.
    # Only changed pixels contribute to spatial distance. Unchanged values
    # remain identical for all methods regardless of their blend weights.
    active = mask
    distance = np.zeros_like(mask, dtype=np.int16)
    for _ in range(5):
        distance += active.astype(np.int16)
        active = active & active[near].all(1)
    links = mask[near].sum(1)
    return dict(hard=8, fade=(3 + distance)[:, None], border=np.where(links < 4, 4, 8)[:, None],
                smooth=(4 + links.astype(np.int16))[:, None], quarter=2, half=4, three=6,
                rim=np.where(links < 4, 2, 8)[:, None], linear=np.minimum(8, 2 * distance)[:, None])


def stats(x, y):
    a, b = np.abs(x), np.abs(y)
    one, two = a.max(-1) >= 64, b.max(-1) >= 64
    return dict(delta=int(b.sum() - a.sum()), fixed=int((one & ~two).sum()),
                added=int((~one & two).sum()))


def gradient(x, y, i, j):
    # x and y are RGB residuals against the same withheld frame.
    return stats(x[i] - x[j], y[i] - y[j])


def compare(index, data, shape=SHAPE, left=0, right=0, *, blends=weights):
    """Compare every correction and every incident edge exactly once."""
    origin, trial, truth = data.astype(np.int16)
    near = neighbors(index, shape)
    tile = index % shape[1] // 32 + (index // shape[1] // 32) * ((shape[1] + 31) // 32)
    previous = {}
    for k, (before, after, target) in enumerate(zip(origin, trial, truth, strict=True)):
        mask = (after != before).any(1)
        active = mask[:, None]
        a, b = np.nonzero(active & ~mask[near])
        c, d = np.nonzero(active & mask[near] & (near > np.arange(len(index))[:, None]))
        old = before - target
        for method, weight in blends(mask, near).items():
            prediction = (before * (8 - weight) + after * weight + 4) // 8
            new = prediction - target
            values = stats(old[mask], new[mask])
            delta = np.abs(new).sum(1) - np.abs(old).sum(1)
            tiles = np.bincount(tile, weights=delta)
            values.update(worst=int(tiles.max()), lost_tiles=int((tiles > 0).sum()),
                          gained_tiles=int((tiles < 0).sum()))
            groups = dict(edge=gradient(old, new, a, near[a, b]), inner=gradient(old, new, c, near[c, d]))
            # A raw pair begins and ends on truth. For reconstructed
            # endpoints, include their actual signed RGB residuals.
            px, py = previous.get(method, (left, left))
            groups['temporal'] = stats(old - px, new - py)
            if k == len(origin) - 1:
                for name, value in stats(old - right, new - right).items():
                    groups['temporal'][name] += value
            previous[method] = old, new
            for label, group in groups.items():
                values.update({label + '_' + name: v for name, v in group.items()})
            yield dict(method=method, phase=k + 1, moved=int(mask.sum()), edges=len(a),
                       inner=len(c), **values)


def replay(program, root, *, evaluate=compare):
    fingerprints = hashlib.sha256()
    n = 0
    with renderer(program, 'control') as base, renderer(program, 'detail') as trial:
        for name, start, reset, a, b, truth, _ in recordings(root):
            x = base(a, b, reset, len(truth))
            y = trial(a, b, reset, len(truth))
            for before, after in zip(x, y, strict=True):
                fingerprints.update(hashlib.sha256(before).digest() + hashlib.sha256(after).digest())
                n += 1
            sample = sparse(x, y, truth)
            if sample is None:
                continue
            for row in evaluate(*sample):
                yield dict(clip=name, start=start, gap=len(truth) + 1, **row)
    require(n == 1786 and fingerprints.hexdigest() == EXPECTED, 'changed replay')


def methods(rows, names=METHODS):
    rows = list(rows)
    result = {}
    for method in names:
        group = [r for r in rows if r['method'] == method]
        total = {k: sum(r[k] for r in group) for k in group[0]
                 if k not in ('method', 'clip', 'start', 'gap', 'phase', 'worst')}
        total.update(frames_better=sum(r['delta'] < 0 for r in group),
                     frames_worse=sum(r['delta'] > 0 for r in group),
                     with_new_severe=sum(r['added'] > 0 for r in group),
                     worst=max(r['worst'] for r in group))
        result[method] = total
    return result


def summary(rows, names=METHODS):
    result = dict(frames=1786, output_sha256=EXPECTED, methods=methods(rows, names))
    control = result['methods']['hard']
    require([control[k] for k in ('frames_better', 'frames_worse', 'delta', 'fixed', 'added')] ==
            [599, 90, -6490202, 4798, 898], 'changed spatial evidence')
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('program', type=Path)
    parser.add_argument('root', type=Path)
    args = parser.parse_args()
    print(json.dumps(summary(replay(args.program, args.root)), indent=2))
