"""Controlled comparison of a bounded one-refresh pacing adjustment."""
import argparse
import csv
import hashlib
import json
import runpy
from pathlib import Path
from statistics import mean
import subprocess

from planner import PACER, checked, matrix_source
from worker import HERE, require

CSV = '22cca013df10757330d3ab8d65ebc1e1ca4ea319ef4bc2c1b6a8b299bc2120f7'


def variant(original):
    """Clone only the pacer class, retaining the original readiness calculation."""
    trial = runpy.run_path(str(HERE.parents[3] / 'app/gpu/fast_drop.py'))
    return trial['paced_class'](original.encode()).decode()


def matrix(dd, paired, out):
    matrix_source(dd, paired, out)
    inc = paired / 'trial/include'
    (out / 'trial.h').write_text(variant(checked(inc / 'zerofg/inline_pacer.h', PACER)))
    command = ['c++', '-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror',
               '-I', out, '-I', inc, HERE / 'align_matrix.cpp', '-o', out / 'compare']
    subprocess.run(command, check=True)
    log = out / 'results.csv'
    with log.open('w') as stream:
        subprocess.run([out / 'compare'], stdout=stream, check=True)
    require(hashlib.sha256(log.read_bytes()).hexdigest() == CSV, 'unrecognized schedule')
    with log.open() as stream:
        rows = list(csv.DictReader(stream))
    pairs = list(zip(rows[::2], rows[1::2], strict=True))
    require(len(pairs) == 3696, 'incomplete matrix')
    fields = ['phase', 'source', 'mult', 'pattern']
    for a, b in pairs:
        require(a['trial'] == '0' and b['trial'] == '1' and all(a[k] == b[k] for k in fields), 'unpaired clock')
    summary = {'sha256': CSV, 'schedules': len(pairs), 'groups_per_schedule': 192}
    for field in ('weak', 'excess', 'changes', 'held', 'mean_ms', 'max_ms', 'first_ms'):
        delta = [float(b[field])-float(a[field]) for a, b in pairs]
        summary[field] = dict(lower=sum(x < 0 for x in delta), higher=sum(x > 0 for x in delta),
                              mean=round(mean(delta), 6), peak=round(max(delta), 6))
    summary['worse'] = [{k: b[k] for k in fields} for a, b in pairs if int(a['changes']) < int(b['changes'])]
    summary['clock'] = {}
    for hz, mult in ((30, 4), (40, 3), (40, 4)):
        for name in ('steady', 'scatter', 'drift', 'wave', 'lag', 'heavy'):
            subset = [p for p in pairs if (int(p[0]['source']), int(p[0]['mult']), p[0]['pattern']) == (hz, mult, name)]
            require(len(subset) == 16, 'anchor coverage')
            summary['clock'][f'{hz}x{mult}.{name}'] = {
                k: [round(mean(float(p[i][k]) for p in subset), 6) for i in (0, 1)]
                for k in ('weak', 'changes', 'held', 'mean_ms', 'first_ms')}
    return summary


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('dd', 'paired', 'out'):
        parser.add_argument(key, type=lambda p: Path(p).resolve())
    print(json.dumps(matrix(**vars(parser.parse_args())), indent=2))
