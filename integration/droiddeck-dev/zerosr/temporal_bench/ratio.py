#!/usr/bin/env python3
"""How good is a picture of one output size from every internal size?

  ratio.py WORK TEXDIR CHAIN RENDER SCORE [--heights ...] [--seqs ...] [--arms ...] [--frames 34]

Renders each sequence once with its truth at the output size and, for each internal size, once
without and once with jitter. Every arm runs through the compositor's own chain (chain_replay),
is scored against the truth (score.cpp) and deleted: WORK/scores.json keeps the numbers.
A curve without cliffs has no step between neighbours, above all beside 1.5 x and 2 x.
"""
import argparse, fcntl, hashlib, json, os, re, shutil, subprocess, tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from sr_reference import checked, planes

HEIGHTS = [360, 396, 432, 480, 520, 536, 540, 544, 576, 612, 648, 684, 714, 720, 726, 768, 810, 864, 936, 1008, 1050]
SEQS = ['forest_rest', 'forest_walk', 'forest_pan', 'town_rest', 'town_walk', 'town_turn']
# name: (jittered input, chain_replay arguments). A number behind a filter's name is its sharpness slider, 75 without one.
ARMS = {
    **{f'{n}{p}': (0, [f'stock={m}:{75 if p == "" else p}']) for n, m in (('fsr', 4), ('sgsr', 3), ('sgsrhq', 8), ('nis', 7), ('zsr', 9)) for p in ('', 0, 20, 25, 50, 100)},
    'base': (0, ['temporal=0', 'grid=off']), 'lite': (0, ['temporal=0', 'grid=lite']), 'full': (0, ['temporal=0', 'grid=full']), 'any': (0, ['temporal=0', 'grid=any', 'sharp=0.20']),
    'acc': (1, ['temporal=1', 'grid=lite', 'sharp=0.20']), 'accfull': (1, ['temporal=1', 'grid=full', 'sharp=0.20']), 'accany': (1, ['temporal=1', 'grid=any', 'sharp=0.20']), 'accoff': (1, ['temporal=1', 'grid=off', 'sharp=0.20']),
}


def check_corpus(work, render, textures, out, frames, across, seed):
    """Never compare new output to a different camera, texture set or geometry."""
    def digest(path):
        return hashlib.sha256(Path(path).read_bytes()).hexdigest()
    spec = dict(render=digest(render), out=out, frames=frames, across=across, seed=seed,
                textures={p.name: digest(p) for p in sorted(textures.glob('*.rgba'))})
    if not spec['textures']:
        raise ValueError(f'no scene textures in {textures}')
    manifest = work / 'corpus.json'
    with (work / 'scores.lock').open('a') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        if manifest.exists():
            if json.loads(manifest.read_text()) != spec:
                raise ValueError('different renderer, textures, shape, frames or seed: use another WORK')
        elif (work / 'scores.json').exists() or any(work.glob('*/*/done')):
            raise ValueError('old bench cache without corpus metadata: use a fresh WORK')
        else:
            manifest.write_text(json.dumps(spec, indent=2) + '\n')


def check_replay(frames, jittered, output, pixels, stdout):
    counts = [int(row.split()[3]) for row in stdout.splitlines()]
    if len(counts) != frames or output.stat().st_size != frames * pixels * 4:
        raise ValueError('incomplete frame or label stream')
    # score.cpp starts at 14 and includes the previous picture in its motion error.
    if jittered:
        if any(counts[i] != counts[i - 1] + 1 for i in range(13, frames)):
            raise ValueError('temporal lock missing during the scored interval')
    elif counts[-1]:
        raise ValueError('temporal lock in a spatial run')
    return counts[-1]


def main():
    p = argparse.ArgumentParser(); [p.add_argument(x) for x in ('work', 'tex', 'chain', 'render', 'score')]
    p.add_argument('--heights', nargs='*', type=int, default=HEIGHTS); p.add_argument('--seqs', nargs='*', default=SEQS)
    p.add_argument('--arms', nargs='*', default=['fsr', 'fsr0', 'sgsr', 'base', 'lite', 'full', 'acc']); p.add_argument('--frames', type=int, default=34); p.add_argument('--jobs', type=int, default=int(os.environ.get('THOR_JOBS', 8)))
    p.add_argument('--out', default='1920x1080'); p.add_argument('--across', type=float, default=1., help='width of the source as a share of the even one: another ratio across than down (use another WORK)'); p.add_argument('--tag', default='', help='suffix for the arm names, for a changed chain')
    p.add_argument('--extra', nargs='*', default=[], help='more chain arguments'); p.add_argument('--keep', help='folder for the last frame of every arm')
    p.add_argument('--seed', type=int, default=7)
    a = p.parse_args(); w = Path(a.work).resolve(); w.mkdir(parents=True, exist_ok=True); ow, oh = map(int, a.out.split('x'))
    if a.frames <= 14 or not a.arms or any(n not in ARMS for n in a.arms):
        p.error('need at least 15 frames and known arms')
    if any(not re.fullmatch('[a-z0-9]+_[a-z0-9]+', q) for q in a.seqs):
        p.error('expected scene_path names, e.g. forest_walk')
    chain, render, score = (str(Path(x).resolve()) for x in (a.chain, a.render, a.score))
    builds = {name: hashlib.sha256(Path(program).read_bytes()).hexdigest()
              for name, program in (('chain', chain), ('score', score))}
    db = w / 'scores.json'
    size = lambda h: (round(h * ow / oh * a.across / 2) * 2, h)
    if min(ow, oh) < 64 or not 0 < a.across or any(min(size(h)) < 64 for h in a.heights):
        p.error('expected source and output dimensions of at least 64')
    check_corpus(w, render, Path(a.tex), a.out, a.frames, a.across, a.seed)

    def draw(job):
        q, h, jit = job; scene, seq = q.split('_'); d = w / q / ('truth' if h is None else f'{h}{"j" if jit else ""}')
        d.parent.mkdir(parents=True, exist_ok=True)
        with d.with_suffix('.lock').open('a') as lock:
            fcntl.flock(lock, fcntl.LOCK_EX)
            if (d / 'done').exists(): return
            shutil.rmtree(d, ignore_errors=True); d.mkdir(); i = size(h or 720)
            subprocess.run([render, a.tex, d, scene, seq, str(a.frames), f'in={i[0]}x{i[1]}', f'out={a.out}', f'seed={a.seed}', f'pattern={"rgss" if jit else "off"}', f'truth={int(h is None)}'], check=True, capture_output=True)
            (d / 'done').touch()

    def run(job):
        q, h, n = job; key = f'{q}/{h}/{n}{a.tag}'
        jit, args = ARMS[n]; d = w / q / f'{h}{"j" if jit else ""}'; i = size(h)
        with tempfile.TemporaryDirectory(dir=w) as t:
            o = Path(t) / 'o.rgba'; env = {**os.environ, 'VK_ICD_FILENAMES': os.environ.get('VK_ICD_FILENAMES', '/usr/share/vulkan/icd.d/nvidia_icd.json')}
            r = subprocess.run([chain, d / 'in.rgba', d / 'labels.txt', o, f'size={i[0]}x{i[1]}', f'out={a.out}', *args, *a.extra], cwd=t, env=env, capture_output=True, text=True)
            if r.returncode: raise RuntimeError(f'{key}: {(r.stderr or r.stdout)[-300:]}')
            locked = check_replay(a.frames, jit, o, ow * oh, r.stdout)
            # Input-only renders do not carry truth. Score the same complete
            # reference at every ratio, including cached inputs with old links.
            truth = d.parent / 'truth'
            s = json.loads(subprocess.run([score, truth, o, f'size={a.out}'], capture_output=True, text=True, check=True).stdout)
            checked(references[q], s)
            if 'all' not in s: raise ValueError(f'{key}: no samples scored')
            s.update(locked=locked, builds=builds, args=[*args, *a.extra])
            if a.keep:
                k = Path(a.keep); k.mkdir(parents=True, exist_ok=True)
                with open(o, 'rb') as f: f.seek(-ow * oh * 4, 2); (k / f'{q}_{h}_{n}{a.tag}.rgba').write_bytes(f.read())
        return key, s

    draws = [(q, h, j) for q in a.seqs for h in a.heights for j in sorted({ARMS[n][0] for n in a.arms})]
    with ThreadPoolExecutor(min(a.jobs, 4)) as ex:
        list(ex.map(draw, [(q, None, 0) for q in a.seqs]))
        references = {q: planes(w / q / 'truth', a.frames * ow * oh) for q in a.seqs}
        list(ex.map(draw, draws))
    # Other tools can replay the input folders on their own. Repair older
    # links under the same draw lock, without replacing a link in use.
    for q, h, jit in draws:
        d = w / q / f'{h}{"j" if jit else ""}'
        with d.with_suffix('.lock').open('a') as lock:
            fcntl.flock(lock, fcntl.LOCK_EX)
            for name in references[q]:
                path, target = d / name, Path('..') / 'truth' / name
                if not path.is_symlink() or path.readlink() != target:
                    path.unlink(missing_ok=True)
                    path.symlink_to(target)
    with ThreadPoolExecutor(a.jobs) as ex:
        new = dict(ex.map(run, [(q, h, n) for h in a.heights for q in a.seqs for n in a.arms]))
    with open(w / 'scores.lock', 'w') as lock:                                       # several runs, each with sizes of its own, may share one file
        fcntl.flock(lock, fcntl.LOCK_EX)
        res = {**(json.loads(db.read_text()) if db.exists() else {}), **new}
        db.with_suffix('.new').write_text(json.dumps(res)); db.with_suffix('.new').replace(db)
    table(res, a.heights, a.seqs, [n + a.tag for n in a.arms], oh)


def table(res, heights, seqs, arms, oh=1080):
    width = max(9, max(map(len, arms)) + 1)
    for m, c in (('err', 'all'), ('flick2', 'all'), ('detail', 'all')):
        print(f'\n{m:10s}' + ''.join(f'{n:>{width}s}' for n in arms))
        for h in heights:
            v = [[res.get(f'{q}/{h}/{n}', {}).get(c, {}).get(m) for q in seqs] for n in arms]
            print(f'{h:4d} {oh / h:4.2f}' + ''.join(f'{sum(x) / len(x):{width}.3f}' if None not in x else f'{"-":>{width}s}' for x in v))


if __name__ == '__main__': main()
