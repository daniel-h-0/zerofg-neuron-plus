"""Compare cut decisions, camera geometry and the independent Neuron+ scalar worker."""
import argparse
from contextlib import ExitStack
import hashlib
import json
from pathlib import Path
import sys
import tempfile
import zlib

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
from cases import SETS, build_neuron, neuron, records
from probe import CANDIDATE, REFERENCE
import control_score
from rim_replay import renderer, require, sha

NEGATIVE = ('still', 'edit', 'mirror_edit', 'hard_edit', 'held')
METRICS = ('rgb', 'severe', 'gradient', 'bad_gradient', 'temporal', 'bad_temporal')


def local(old, new, target):
    """Account for local regressions even when the whole-frame error decreases."""
    def fields(frame):
        e = np.abs(frame[..., :3].astype(np.int16) - target[..., :3])
        return e.sum(2, dtype=np.int32), np.max(e, axis=2) >= 64
    before, initial = fields(old)
    after, final = fields(new)
    height, width = target.shape[:2]
    diff = np.add.reduceat(after - before, np.arange(0, height, 32), axis=0)
    tiles = np.add.reduceat(diff, np.arange(0, width, 32), axis=1)
    return dict(tiles=tiles.size, better=int((tiles < 0).sum()), worse=int((tiles > 0).sum()),
                worst_rgb=int(tiles.max(initial=0)), fixed=int((initial & ~final).sum()),
                introduced=int((final & ~initial).sum()))


def metrics(scorer, a, b, targets, frames):
    last = previous = a
    rows = []
    for i, (picture, target) in enumerate(zip(frames, targets, strict=True), 1):
        rows.append(scorer(i == len(targets), picture, target, last, previous, b, b))
        last, previous = picture, target
    return rows


def pair(meta, scorer, x, y, n, flags, cut, a, b, t, suppressed=None):
    gap = len(t) + 1
    same = np.array_equal
    changed = not same(x, y)
    require(not changed or cut, 'changed non-cut')
    if cut:
        require(all(same(f, b) for f in x), 'unexpected default timing')
    if flags & 8:
        require(all(same(f, a if 2*i <= gap else b) for i, f in enumerate(n, 1)),
                'unexpected Neuron cut timing')
    if meta['group'] in ('still', 'held'):
        require(all(same(f, b) for f in (*x, *n)), 'changed repeated endpoint')
    require((y[..., 3] == 255).all(), 'changed alpha')
    if meta.get('orientation') == 'mirror' and meta['seed'] == 211 and len(a) == 1080:
        require(zlib.crc32(n) == 0xc212b594, 'cross-route mirror control')
    old = metrics(scorer, a, b, t, x)
    scores = dict(control=old, neuron=metrics(scorer, a, b, t, n),
                  trial=metrics(scorer, a, b, t, y) if changed else old)
    if suppressed is not None:
        require(cut or same(x, suppressed), 'non-cut changed by diagnostic')
        scores['bypass'] = metrics(scorer, a, b, t, suppressed)
        samples = [control_score.controls(a, b, i, gap) for i in range(1, gap)]
        for key in ('hold', 'nearest', 'blend'):
            scores[key] = metrics(scorer, a, b, t, [s[key] for s in samples])
    tile_rows = [local(*q) for q in zip(x, y, t, strict=True)] if changed else []
    packet = hashlib.sha256(bytes((gap, meta['seed'])))
    for data in (a, b, t):
        packet.update(data)
    return dict(meta, packet=packet.hexdigest(), endpoints=[sha(a), sha(b)], gap=gap, height=len(a), cut=cut, flags=flags,
                control=sha(x), trial=sha(y), neuron=sha(n), changed=changed,
                scores=scores, local=tile_rows)


def replay(name, height, worker, scorer, tmp, args):
    ref = args.reference / f'replay/fg-{height}'
    trial = args.candidate / f'replay/fg-{height}'
    with ExitStack() as stack:
        normal = stack.enter_context(renderer(ref, 'control', REFERENCE))
        mark = stack.enter_context(renderer(ref, 'mark', REFERENCE))
        gpu = stack.enter_context(renderer(trial, 'control', CANDIDATE))
        cpu = stack.enter_context(neuron(worker, height))
        bypass = stack.enter_context(renderer(ref, 'bypass', REFERENCE)) if name == 'original' else None
        cases = records(name, height, tmp, args.study, args.captures, args.textures)
        for meta, a, b, t in cases:
            inputs = a, b, meta.get('reset', True), len(t)
            x = normal(*inputs)
            diagnostic = mark(*inputs).copy()
            alpha = diagnostic[0, 0, 0, 3]
            require(alpha in (0, 255) and (diagnostic[..., 3] == alpha).all(), 'mixed cut markers')
            diagnostic[..., 3] = 255
            require(np.array_equal(diagnostic, x), 'changed colors in cut marker')
            flags, n = cpu(*inputs)
            y = gpu(*inputs)
            alt = bypass(*inputs) if bypass else None
            yield pair(meta, scorer, x, y, n, flags, bool(alpha == 0), a, b, t, alt)


def aggregate(rows):
    pixels = sum((r['gap'] - 1) * r['height'] ** 2 * 16 // 9 for r in rows)
    result = dict(pairs=len(rows), phases=sum(r['gap'] - 1 for r in rows),
                  gpu_cuts=sum(r['cut'] for r in rows), neuron_cuts=sum(bool(r['flags'] & 8) for r in rows),
                  changed=sum(r['changed'] for r in rows), pixels=pixels)
    if not rows:
        return result
    for key in rows[0]['scores']:
        samples = [s for row in rows for s in row['scores'][key]]
        stats = {field: sum(s[field] for s in samples) for field in control_score.FIELDS}
        stats['mae'] = round(stats['rgb'] / (3 * pixels), 6)
        if stats['reference']:
            stats['contrast'] = round(stats['amplitude'] / stats['reference'], 6)
        result[key] = stats
    return result


def summarize(rows):
    changed = [r for r in rows if r['changed']]
    cut = [r for r in rows if r['cut']]
    negatives = [r for r in changed if r['group'] in NEGATIVE]
    require(not negatives, 'changed edit or held-frame control')
    losses = []
    for r in changed:
        for i, (x, y) in enumerate(zip(r['scores']['control'], r['scores']['trial'], strict=True), 1):
            worse = [k for k in METRICS if y[k] > x[k]]
            if worse:
                losses.append([r['height'], r['group'], r['seed'], i, worse])
    tiles = [q for r in changed for q in r['local']]
    spatial = {k: sum(q[k] for q in tiles) for k in ('tiles', 'better', 'worse', 'fixed', 'introduced')}
    spatial['worst_rgb'] = max((q['worst_rgb'] for q in tiles), default=0)
    groups = {}
    for name in sorted({r['group'] for r in rows}):
        totals = aggregate([r for r in rows if r['group'] == name])
        groups[name] = {k: totals[k] for k in ('pairs', 'phases', 'gpu_cuts', 'neuron_cuts', 'changed')}
        for key in ('control', 'neuron', 'trial'):
            groups[name][key + '_mae'] = totals[key]['mae']
    encoded = json.dumps(rows, sort_keys=True, separators=(',', ':')).encode()
    return dict(all=aggregate(rows), changed=aggregate(changed), groups=groups,
                local=spatial, losses=losses, sha256=hashlib.sha256(encoded).hexdigest(),
                **({'cuts': aggregate(cut)} if rows[0]['group'] == 'crown' else {}))


def run(args):
    rows = {name: [] for name in args.sets}
    with tempfile.TemporaryDirectory() as temp:
        folder = Path(temp)
        scorer = control_score.scorer(folder)
        for height in (720, 1080):
            worker = build_neuron(args.study, height, folder)
            for name in args.sets:
                if name == 'warm' and height != 720:
                    continue
                rows[name].extend(replay(name, height, worker, scorer, folder, args))
                print(f'{name} through {height}p, {len(rows[name])} pairs complete', file=sys.stderr)
    return rows


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('study', 'captures', 'textures', 'reference', 'candidate'):
        parser.add_argument(name, type=lambda p: Path(p).resolve())
    parser.add_argument('--sets', choices=SETS, nargs='+', default=SETS)
    parser.add_argument('--rows', type=Path, help='optional fresh output file for the per-pair metrics')
    args = parser.parse_args()
    measured = run(args)
    if args.rows:
        with args.rows.open('x') as output:
            json.dump(measured, output)
    print(json.dumps({k: summarize(v) for k, v in measured.items()}, indent=2))
