#!/usr/bin/env python3
"""Cross two endpoint streams after planning, keeping both ordinary outputs."""
import argparse
import csv
import io
import json
import os
from pathlib import Path
import subprocess
import tempfile

from score import COLUMNS, check_hud, digest, endpoints, fixture, schedule

HERE = Path(__file__).resolve().parent


def compare(source, result, adaptive, before, after, gaps):
    if result.exists() or result.is_symlink():
        raise FileExistsError(result)
    info = fixture(source)
    height, count = info['height'], info['frames']
    pixels = height*(height*16//9)
    gaps = gaps or [g for g in (2, 3, 4) if not info['rate'] % g]
    if len(gaps) != len(set(gaps)):
        raise ValueError('duplicate factor')
    with tempfile.TemporaryDirectory(dir=result.parent) as stage:
        work = Path(stage)
        dest = work / 'report'
        dest.mkdir()
        worker = work / 'repaint'
        tool = work / 'metrics'
        compiler = [os.environ.get('CXX', 'c++'), '-std=c++17', '-O3']
        subprocess.run([*compiler, '-ffp-contract=on', '-march=native', '-pthread',
                        f'-DRESIDENT_HEIGHT={height}', '-I', adaptive, HERE / 'repaint.cpp',
                        '-o', worker], check=True)
        subprocess.run([*compiler, '-Werror', '-Wall', '-Wextra', HERE / 'metrics.cpp',
                        '-o', tool], check=True)
        streams, meta = zip(*(endpoints(path, source, info, work) for path in (before, after)))
        report = dict(fixture=info, before=meta[0], after=meta[1], gaps=gaps,
                      products={p.name: digest(p) for p in (HERE / 'metrics.cpp', HERE / 'repaint.cpp',
                                                           tool, worker)}, output_sha256={})
        labels = ['00', '01', '10', '11']
        for name in ('both', 'render_before', 'render_after'):
            (dest / (name+'.csv')).write_text(COLUMNS+'\n')
        with tempfile.TemporaryDirectory() as scratch:
            images = {key: Path(scratch)/(key+'.rgba') for key in labels}
            for gap in gaps:
                entries = list(schedule(info, gap))
                for i in (0, 1):
                    with (dest / f'plan-{gap}-{i}.csv').open('x') as log:
                        subprocess.run([worker, str(gap), str(count), streams[i], streams[1-i],
                                        images[f'{i}{i}'], images[f'{i}{1-i}']], stdout=log, check=True)
                for key in labels:
                    if images[key].stat().st_size != 4*pixels*(count-1)*(gap-1):
                        raise ValueError('incomplete output '+key)
                report['output_sha256'][gap] = {k: digest(v) for k, v in images.items()}
                if meta[0]['real_sha256'] == meta[1]['real_sha256']:
                    if len(set(report['output_sha256'][gap].values())) != 1:
                        raise ValueError('same-stream repaint drift')
                data = ''.join('%d %d %d %d %d\n' % e for e in entries)
                for name, a, b in [('both', '00', '11'), ('render_before', '00', '01'),
                                   ('render_after', '10', '11')]:
                    cmd = [tool, str(height), str(gap), source,
                           streams[int(a[1])], images[a], streams[int(b[1])], images[b], '0']
                    rows = subprocess.run(cmd, input=data, text=True, stdout=subprocess.PIPE, check=True).stdout
                    parsed = list(csv.DictReader(io.StringIO(COLUMNS+'\n'+rows)))
                    check_hud(parsed)
                    actual = [(int(r['gap']), int(r['start']), int(r['phase']), int(r['pixels']))
                              for r in parsed if r['zone'] == 'all']
                    if actual != [(gap, t, p, pixels) for t, p, *_ in entries]:
                        raise ValueError('missing targets or pixels')
                    with (dest / (name+'.csv')).open('a') as log:
                        log.write(rows)
                for path in images.values():
                    path.unlink()
        for path, metadata in zip(streams, meta):
            if digest(path) != metadata['real_sha256']:
                raise ValueError('endpoint changed during replay')
        report['measurement_sha256'] = {p.name: digest(p) for p in dest.glob('*.csv')}
        (dest / 'info.json').write_text(json.dumps(report, indent=2)+'\n')
        dest.rename(result)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for arg in ('source', 'result', 'adaptive', 'before', 'after'):
        p.add_argument(arg, type=Path)
    p.add_argument('--gap', type=int, choices=(2, 3, 4), nargs='+')
    a = p.parse_args()
    compare(a.source, a.result, a.adaptive, a.before, a.after, a.gap)


if __name__ == '__main__':
    main()
