"""Measure progression through moving, held, cut, flash and panel changes without side information."""
import argparse
from contextlib import ExitStack
import hashlib
import json
import math
from pathlib import Path
import sys
import tempfile

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from chronological import build, observations, schedules
from turn_score import CANDIDATE, METRICS, control_score, local, metrics, renderer, require, sha


PARAMETERS = ((57, 93, 66, 0, 4), (62, -132, -72, 0, 3), (67, 168, -96, 0, 2),
              (77, -113, 109, 0, 3), (82, 0, -120, 0, 4), (97, -89, 0, 0, 2),
              (217, 96, 55, 0, 4), (22, 128, 72, 0, 4))
EDITS = (('left_quarter', 0., .05, 2), ('top_right', .75, 0., 4), ('bottom_left', .04, .74, 4),
         ('off_center', .22, .21, 4), ('thin_corner', .87, .87, 8))


def further():
    for i, seed in enumerate(range(7, 255, 5)):
        if seed not in {cfg[0] for cfg in PARAMETERS}:
            yield seed, (-96, -128, -77, 105, 128, 94)[i % 6], (i * 47) % 145 - 73, 0, i % 3 + 2


def inside(height, cfg):
    # A central pair can be renderable although a preceding view is not.
    w = height * 16 // 9
    seed, dx = cfg[:2]
    f = w * (.27 + .13 * (seed % 4))
    yaw = 3 * math.atan(abs(dx) * .5 / f)
    return math.cos(yaw) - math.hypot(w * .5, height * .5) / f * math.sin(yaw) > .12


def variants(a, b, targets, extra):
    yield 'tracked', b, targets
    height, width = a.shape[:2]
    for tag, u, v, scale in EDITS:
        if extra and tag != 'thin_corner':
            continue
        y = min(height - height // scale, int(v * height))
        x = min(width - width // scale, int(u * width))
        result = b.copy()
        area = result[y:y + height // scale, x:x + width // scale, :3]
        area[:] = 255 - area[:, ::-1]
        # This edit is labeled as a jump immediately after A.
        yield tag, result, np.broadcast_to(result, targets.shape)
    if extra:
        return
    yield 'held', a, np.broadcast_to(a, targets.shape)
    flash = np.full_like(b, 255)
    yield 'strobe', flash, np.broadcast_to(flash, targets.shape)

    def pinned(frame):
        result = frame.copy()
        y, x = height // 3, width // 4
        result[y:y + height // 4, x:x + width // 4] = a[y:y + height // 4, x:x + width // 4]
        return result

    yield 'opaque', pinned(b), np.stack([pinned(t) for t in targets])


def measure(tag, cfg, prior, a, b, t, history, old, new, scorer):
    changed = not np.array_equal(old, new)
    rec = dict(height=a.shape[0], config=cfg, label=tag, prior=sha(prior), a=sha(a), b=sha(b),
               truth=[sha(f) for f in t], initial=history, changed=changed, old=sha(old), new=sha(new))
    if changed:
        rec['before'] = metrics(scorer, a, b, t, old)
        rec['after'] = metrics(scorer, a, b, t, new)
        rec['tiles'] = [local(x, y, target) for x, y, target in zip(old, new, t, strict=True)]
    return rec


def warm(program, h, control, trial, scorer, extra):
    for cfg in further() if extra else PARAMETERS:
        if extra and not inside(h, cfg):
            continue
        lead, middle, _ = observations(program, h, cfg)
        prior, a, _ = lead
        _, b, targets = middle
        anchor = None
        for tag, other, truth in variants(a, b, targets, extra):
            first, second = (prior, a, True, len(truth)), (a, other, False, len(truth))
            history = [sha(control(*first)), sha(trial(*first))]
            if anchor is None:
                anchor = history
            require(anchor == history, 'history changed after reset')
            yield measure(tag, cfg, prior, a, other, truth, history, control(*second), trial(*second), scorer)
        print(h, cfg, file=sys.stderr, flush=True)


def track(program, h, control, trial, scorer):
    # The supplied chronological study has three real intervals in each history.
    for split, tag, cfg in schedules():
        for i, (a, b, truth) in enumerate(observations(program, h, cfg)):
            request = a, b, i == 0, len(truth)
            old, new = control(*request), trial(*request)
            packet = hashlib.sha256(bytes((cfg[-1], cfg[0])))
            for frame in (a, b, truth):
                packet.update(frame)
            changed = not np.array_equal(old, new)
            rec = dict(packet=packet.hexdigest(), height=h, split=split, group=tag, seed=cfg[0], index=i,
                       changed=changed, digest=sha(new))
            if changed:
                rec.update(before=metrics(scorer, a, b, truth, old), after=metrics(scorer, a, b, truth, new))
            yield rec


def aggregate(rows):
    active = [r for r in rows if r['changed']]
    losses = []
    for r in active:
        for i, (x, y) in enumerate(zip(r['before'], r['after'], strict=True), 1):
            fields = [k for k in METRICS if x[k] < y[k]]
            if fields:
                identity = r['config'][0] if 'config' in r else r['seed']
                losses.append([r['height'], identity, r.get('label', r.get('group')), i, fields])
    result = dict(pairs=len(rows), changed=len(active), phases=sum(len(r['before']) for r in active), losses=losses)
    if not active:
        return result
    pixels = sum(len(r['before']) * r['height'] * (r['height'] * 16 // 9) for r in active)
    for side in ('before', 'after'):
        stats = {key: sum(p[key] for r in active for p in r[side]) for key in METRICS}
        stats['mae'] = round(stats['rgb'] / (pixels * 3), 6)
        result[side] = stats
    if 'tiles' in active[0]:
        tiles = [t for r in active for t in r['tiles']]
        fields = ('tiles', 'better', 'worse', 'fixed', 'introduced')
        result['local'] = {k: sum(t[k] for t in tiles) for k in fields}
        result['local']['worst_rgb'] = max(t['worst_rgb'] for t in tiles)
    return result


def summarize(rows, mode):
    expected = {'warm': (144, 16), 'extra': (142, 71), 'track': (156, 52)}
    count, repeats = expected[mode]
    require(len(rows) == count, 'incomplete sequence')
    if mode == 'track':
        keys = [(r['height'], r['group'], r['seed'], r['index']) for r in rows]
        require(sum(r['index'] == 0 for r in rows) == repeats, 'chronological coverage')
        report = dict(all=aggregate(rows))
    else:
        keys = [(r['height'], r['label'], r['config'][0]) for r in rows]
        require(sum(r['label'] == 'tracked' for r in rows) == repeats, 'challenge coverage')
        report = dict(all=aggregate(rows), changed_warmups=sum(r['initial'][0] != r['initial'][1] for r in rows))
        for tag in sorted({r['label'] for r in rows}):
            report[tag] = aggregate([r for r in rows if r['label'] == tag])
    require(len(set(keys)) == count, 'repeated input')
    report['sha256'] = hashlib.sha256(json.dumps(rows, sort_keys=True, separators=(',', ':')).encode()).hexdigest()
    return report


def run(study, reference, candidate, mode, folder):
    scorer = control_score.scorer(folder)
    for h in (720, 1080):
        program = build(study, h, folder)
        with ExitStack() as stack:
            def start(tree):
                return stack.enter_context(renderer(tree / f'replay/fg-{h}', 'control', CANDIDATE))
            args = program, h, start(reference), start(candidate), scorer
            if mode == 'track':
                yield from track(*args)
            else:
                yield from warm(*args, mode == 'extra')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ('study', 'reference', 'candidate'):
        parser.add_argument(arg, type=Path)
    parser.add_argument('mode', choices=('track', 'warm', 'extra'))
    parser.add_argument('--detail', type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        rows = list(run(args.study, args.reference, args.candidate, args.mode, Path(tmp)))
    if args.detail:
        with args.detail.open('x') as stream:
            json.dump(rows, stream)
    print(json.dumps(summarize(rows, args.mode), indent=2))
