"""Score resolved frames against render.cpp's truth, by class of content.

  score.py BINDIR SEQROOT OUTROOT [--only SEQUENCE ...] [--arms ARM ...] [--classes C ...] [--brief]

err     RMS luma error against the truth, 0-255 (lower is better)
flick   RMS change of that error from one frame to the next along the true
        motion: what shimmers although the scene does not (lower is better)
flick2  the same after a small blur, closer to what an eye at the panel sees
detail  high-pass picture projected on the truth's: 1 = all of the detail that
        should be there and in phase with it; noise does not raise it
BINDIR holds score (built from score.cpp). Scores are kept beside the frames.
"""
import argparse, json, subprocess
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ORDER = ['all', 'opaque', 'foliage', 'wire', 'actor', 'held', 'hud']


def one(a, q, o):
    exe, c = Path(a.bin) / 'score', o.with_suffix('.json')
    if not c.exists() or c.stat().st_mtime < max(o.stat().st_mtime, exe.stat().st_mtime):
        c.write_text(subprocess.run([exe, Path(a.seqs) / q, o, f'first={a.first}', f'size={a.size}', 'frames=1'], capture_output=True, text=True, check=True).stdout)
    return q, o.stem, json.loads(c.read_text())


def main():
    p = argparse.ArgumentParser(); [p.add_argument(x) for x in ('bin', 'seqs', 'outs')]
    p.add_argument('--only', nargs='*', default=[]); p.add_argument('--arms', nargs='*', default=[]); p.add_argument('--classes', nargs='*', default=ORDER)
    p.add_argument('--first', type=int, default=14); p.add_argument('--size', default='1920x1080'); p.add_argument('--jobs', type=int, default=12)
    p.add_argument('--brief', action='store_true', help='means over the sequences only')
    a = p.parse_args(); res = {}
    todo = [(q.name, o) for q in sorted(Path(a.outs).iterdir()) if q.is_dir() and (not a.only or q.name in a.only) for o in sorted(q.glob('*.rgba')) if not a.arms or o.stem in a.arms]
    with ThreadPoolExecutor(a.jobs) as ex:
        for q, n, r in ex.map(lambda t: one(a, *t), todo): res.setdefault(q, {})[n] = r
    arms = a.arms or sorted({n for r in res.values() for n in r})
    if not a.brief:
        for q in sorted(res): show(q, res[q], arms, a.classes)
    mean = {}
    for n in arms:                                  # over the sequences every arm has
        qs = [q for q in res if all(m in res[q] for m in arms)]
        for c in a.classes:
            v = [res[q][n][c] for q in qs if c in res[q][n]]
            if v: mean.setdefault(n, {})[c] = {k: sum(x[k] for x in v) / len(v) for k in ('err', 'flick', 'flick2', 'detail')}
    show('MEAN', mean, arms, a.classes)


def show(title, res, arms, classes):
    cls = [c for c in classes if any(c in r for r in res.values())]
    print(f'{title:14s}' + ''.join(f'| {c:^26s}' for c in cls)); print(' ' * 14 + '|   err flick flick2 detail ' * len(cls))
    for n in arms:
        if n in res: print(f'{n:14s}' + ''.join('| {err:5.1f} {flick:5.1f} {flick2:6.2f} {detail:6.2f} '.format(**res[n][c]) if c in res[n] else '|' + ' ' * 27 for c in cls))
    print()


if __name__ == '__main__':
    main()
