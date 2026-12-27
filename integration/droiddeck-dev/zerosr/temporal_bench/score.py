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
import argparse, json, os, subprocess
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from sr_reference import checked, planes

ORDER = ['all', 'opaque', 'foliage', 'wire', 'actor', 'held', 'hud']


def one(a, q, o):
    exe, c, seq, options = Path(a.bin) / 'score', o.with_suffix('.json'), Path(a.seqs) / q, [f'first={a.first}', f'size={a.size}']
    match = getattr(a, 'match', 'auto')
    options.append('match=' + match)
    files = planes(seq)
    sources = [o, exe, *(seq / n for n in files)]
    if c.exists() and c.stat().st_mtime_ns >= max(p.stat().st_mtime_ns for p in sources):
        r = json.loads(c.read_text())
        if r.get('options') == options:
            try:
                return q, o.stem, checked(files, r, match)
            except ValueError:
                pass  # legacy cache or reference type changed
    r = json.loads(subprocess.run([exe, seq, o, *options, 'frames=1'], stdout=subprocess.PIPE, text=True, check=True).stdout) | {'options': options}
    checked(files, r, match)
    c.write_text(json.dumps(r))
    return q, o.stem, r


def main():
    p = argparse.ArgumentParser(); [p.add_argument(x) for x in ('bin', 'seqs', 'outs')]
    p.add_argument('--only', nargs='*', default=[]); p.add_argument('--arms', nargs='*', default=[]); p.add_argument('--classes', nargs='*', default=ORDER)
    p.add_argument('--first', type=int, default=14); p.add_argument('--size', default='1920x1080'); p.add_argument('--jobs', type=int, default=int(os.environ.get('THOR_JOBS', 12)))
    p.add_argument('--brief', action='store_true', help='means over the sequences only')
    p.add_argument('--match', choices=('auto', 'class', 'nearest', 'support', 'strict'), default='auto')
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
