"""Check edge corrections after SR with real endpoint errors in both temporal transitions."""
import argparse
import hashlib
import json
from itertools import groupby
from pathlib import Path
import sys

import numpy as np

from rim_probe import HERE, build, require
from rim_replay import changed, measure, renderer, sha

PIN = '160fdeb2c5fb38f77d0ae61533cca3f461d2b2994dba7d989416dd187fd59a06'
FIELDS = ('clip', 'start', 'left', 'right', 'truth', 'baseline', 'candidate',
          'delta', 'fixed', 'added', 'moved', 'hud', 'worst', 'best')


def inputs():
    path = Path(__file__).resolve().with_name('chain-inputs.json')
    require(build.digest(path) == PIN, 'stacked replay controls')
    return json.loads(path.read_text())


def samples(source, retained, joint, h, mode):
    for name, digest in {
        'occluder.py': '53fcc1454622416423a1468b57b188d5fe3e53eb03505ea7b98097a7a0074eda',
        'score.py': 'ebf2e24ec12b7867ffa9a92ca70737dcf133465c1e343c09e8674fe80426713f',
        'reconstruct.py': 'd242608324c1b9ab676c52e9f3ebd4bd4c9cdf3aebcec2eddd72cb3762366d8f',
        'render.py': '6d774867145390049248f88902c5875618dda930455f806499931dd49f8ccddd',
    }.items():
        require(build.digest(joint / name) == digest, 'joint replay ' + name)
    require(build.digest(HERE.parent / 'ink/clips.py') ==
            '6418e82533681cae9e569d93ccbffdbf1b49a4f4c744a1fb12c15f09cadad484', 'jitter source')
    sys.path.insert(0, str(joint))
    from occluder import compose, expose, endpoints, fixture
    sys.path.insert(0, str(HERE.parent / 'ink'))
    from clips import draw
    pins = inputs()[str(h)][mode]
    pre = mode == 'pre'
    if pre:
        schedule = {key: [{'start': t} for t in range(14, 23)] for key in pins['clips']}
    else:
        packet = source / f'chain-{h}.json'
        require(build.digest(packet) == pins['source'], 'EV4 packet')
        items = json.loads(packet.read_text()).values()
        schedule = {key: list(rows) for key, rows in groupby(items, lambda r: r['clip'])}
    seen = {}

    def read(p, n, alpha=True):
        require(p.stat().st_size == n * h * (h * 16 // 9) * (4 if alpha else 1), 'wrong image count')
        return np.memmap(p, mode='r', dtype='u1', shape=(n, h, h * 16 // 9, *((4,) if alpha else ())))

    for clip, entries in schedule.items():
        scene, kind, version, model = clip.split('_')
        root = source / f'{scene}-{h}'
        if scene not in seen:
            info = fixture(root)
            require((info['height'], info['frames'], info['warm'], info['rate'], info['fps']) ==
                    (h, 24, 14, 2, 60), 'cadence')
            n = len(info['ticks'])
            seen[scene] = (info, read(root / 'truth.rgba', n), read(root / 'coverage.r8', n, False))
        info, truth, coverage = seen[scene]
        if pre:
            record = pins['clips'][clip]
            require(model == 'rw1' and build.digest(root / 'manifest.json') == record['source'], 'RW1 input')
            path = retained / f'rw1-{scene}-{h}-{kind}-{version}' / 'real.rgba'
            provenance = json.loads(path.with_name('info.json').read_text())
            require(all(provenance[k] == v for k, v in record.items()), 'RW1 provenance')
            require(build.digest(path) == record['retained'], 'RW1 output')
            frames = read(path, 10)
        else:
            path, meta = endpoints(source / f'{scene}-{h}-ev4', root, info, None)
            require(model == 'ev4' and meta['coverage']['corrections'] == 24, 'EV4 output')
            frames = read(path, 24)

        def layer(frame, tick):
            if pre:
                return draw(frame, h, tick - 28, kind, int(version))
            if kind in ('clean', 'held'):
                return frame, np.zeros(frame.shape[:2], dtype='u1')
            return compose(frame, tick - 28, 2, kind, int(version))

        for index, entry in enumerate(entries):
            start = entry['start']
            a, m, b = (info['ticks'].index(2 * start + k) for k in range(3))
            ga, left = layer(truth[a], 2 * start)
            gm, labels = layer(truth[m], 2 * start + 1)
            gb, right = layer(truth[b], 2 * start + 2)
            if pre:
                x, y = frames[start - 14], frames[start - 13]
            elif kind == 'held':
                x = y = ga = gb = gm = frames[entries[0]['start']]
            else:
                x = layer(frames[start], 2 * start)[0]
                y = layer(frames[start + 1], 2 * start + 2)[0]
            expose(labels, left, right)
            if kind == 'clean':
                labels[coverage[m] != 0] = 1
            if not pre:
                hashed = hashlib.sha256(x)
                hashed.update(y)
                require(hashed.hexdigest() == entry['endpoints_sha256'] and sha(gm) == entry['target_sha256'] and
                        sha(labels) == entry['ids_sha256'], 'EV4 ground truth or endpoint')
            yield clip, start, not index, x, y, ga, gm, gb, labels


def transitions(a, b, ga, gm, gb, x, y, labels):
    # A and B are identical in both replays. At every changed pixel,
    # compare the changes in error to the real reconstructed endpoints.
    j, i = np.nonzero(changed(x, y))

    def error(frame, truth):
        return frame[j, i, :3].astype('i2') - truth[j, i, :3]

    left, right = error(a, ga), error(b, gb)
    ordinary, trial = error(x, gm), error(y, gm)
    into = np.abs(trial - left) - np.abs(ordinary - left)
    back = np.abs(trial - right) - np.abs(ordinary - right)
    zones = labels[j, i]
    return dict(into=int(into.sum()), back=int(back.sum()), residual=int(into.sum() + back.sum()),
                hud=int((zones == 6).sum()), foreground=int(((zones >= 2) & (zones <= 5)).sum()),
                exposed=int((zones == 7).sum()))


def replay(program, records):
    last = None
    with renderer(program, 'control') as base, renderer(program, 'detail') as trial:
        for clip, t, reset, a, b, ga, gm, gb, labels in records:
            require(reset or sha(a) == last, 'unexpected sequence break')
            last = sha(b)
            x = base(a, b, reset, 1)[0]
            y = trial(a, b, reset, 1)[0]
            stats = measure(x, y, gm, False)
            stats.update(transitions(a, b, ga, gm, gb, x, y, labels))
            yield dict(clip=clip, start=t, left=sha(a), right=last, truth=sha(gm), baseline=sha(x),
                       candidate=sha(y), source_a=sha(ga), source_b=sha(gb), labels=sha(labels), **stats)


def summary(rows):
    keys = ('delta', 'fixed', 'added', 'moved', 'into', 'back', 'residual', 'hud', 'foreground', 'exposed')
    return dict(pairs=len(rows), better=sum(r['delta'] < 0 for r in rows), worse=sum(r['delta'] > 0 for r in rows),
                smoother=sum(r['residual'] < 0 for r in rows), rougher=sum(r['residual'] > 0 for r in rows),
                both=sum(r['delta'] < 0 and r['residual'] < 0 for r in rows),
                winners_with_loss=sum(r['delta'] < 0 and r['worst'] > 0 for r in rows),
                winners_with_added=sum(r['delta'] < 0 and r['added'] > 0 for r in rows),
                worse_in=sum(r['into'] > 0 for r in rows), worse_out=sum(r['back'] > 0 for r in rows),
                worst=max(r['worst'] for r in rows), **{k: sum(r[k] for r in rows) for k in keys})


def verify(rows, pins):
    digest = hashlib.sha256()
    for r in rows:
        digest.update((','.join(str(r[k]) for k in FIELDS) + '\n').encode())
    require(len(rows) == pins['rows'] and digest.hexdigest() == pins['control'], 'changed control or score')
    clips = {}
    for name, group in groupby(rows, lambda r: r['clip']):
        values = list(group)
        clips[name] = {k: sum(r[k] for r in values) for k in ('delta', 'residual', 'added', 'fixed')}
    encoded = json.dumps(rows, sort_keys=True).encode()
    require(sha(encoded) == pins['replay'], 'changed endpoint truth, labels or residual')
    exceptions = [{k: row[k] for k in ('clip', 'start', 'delta', 'into', 'back', 'residual')}
                  for row in rows if row['delta'] > 0 or row['residual'] > 0]
    return dict(all=summary(rows), clips=clips, exceptions=exceptions, replay=sha(encoded))


def run(out, render=None):
    report = {}
    if render:
        build_dir, source, retained, joint = render
        out.mkdir(parents=True)
    for h in (720, 1080):
        for mode in ('pre', 'post'):
            name = f'{mode}-{h}'
            path = out / (name + '.json')
            if render:
                records = samples(source, retained, joint, h, mode)
                rows = list(replay(build_dir / f'replay/fg-{h}', records))
            else:
                rows = json.loads(path.read_text())
            report[name] = verify(rows, inputs()[str(h)][mode])
            if render:
                path.write_text(json.dumps(rows, indent=2) + '\n')
    return report


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('out', type=Path)
    parser.add_argument('--render', nargs=4, type=Path, metavar=('BUILD', 'SOURCE', 'RETAINED', 'JOINT'))
    args = parser.parse_args()
    print(json.dumps(run(args.out, args.render), indent=2))
