"""Review earlier first inserts against the same submission, fence and output-capacity records."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile

from available import HERE, plan, replay, report
from available_matrix import exercise
from margins import runs, study

SEEDS = (0x81a8c4, 0x410a60, 0xfe71aa, 0x217427, 0x2d0384, 0xe3a42f, 0x2dd074, 0x981abc, 0x2734ca, 0x10b252)
HEADERS = {'shorter': '096781ec8fdba6234e7c483ee07a6b207d7cf73bf4b7716c92a08e4ed4e20746',
           'guarded': '04aa6ef9705c4381340dc3cd3b70c6e121908ad069af9016986d2a2b7345c499'}
FIELDS = ('groups', 'fewer', 'extra', 'earlier', 'later', 'early_real', 'late_real',
          'lost_lead', 'gained_lead', 'lost_fence')


def digest(data):
    return hashlib.sha256(data).hexdigest()


def stress(binary, seeds):
    logs = b''
    totals = [0] * len(FIELDS)
    min_spare = []
    for seed in seeds:
        output = subprocess.check_output([binary, hex(seed)])
        for expected, line in zip(range(5), output.splitlines(), strict=True):
            mode, *values, spare = map(int, line.split())
            plan.require(mode == expected and values[0] == 40960, 'missing stress periods')
            totals = [a+b for a, b in zip(totals, values, strict=True)]
            min_spare.append(spare)
        logs += output
    return dict(seeds=[hex(k) for k in seeds], **dict(zip(FIELDS, totals, strict=True)),
                min_predicted_spare_ns=min(min_spare), sha256=digest(logs))


def exercise_clocks(adapter, host, tmp):
    include = host / 'trial/include'
    out = {}
    for name, pin in HEADERS.items():
        directory = tmp / name
        matrix = exercise(adapter, host, directory, name == 'guarded')
        s = (directory / 'trial.h').read_text().replace('class ShorterPacer {', 'class TrialPacer {')
        plan.require(digest(s.encode()) == pin, 'different clock')
        binary = directory / 'stress'
        subprocess.run(['c++', '-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror', '-I', directory,
                        '-I', include, HERE / 'stress.cpp', '-o', binary], check=True)
        out[name] = dict(class_sha256=pin, matrix=matrix, first=stress(binary, (0xb87423,)),
                         repeat=stress(binary, SEEDS[:5]))
        if name == 'guarded':
            out[name]['fresh'] = stress(binary, SEEDS[5:])
    return out


def capture(folder, include, trial, tmp):
    raw = plan.score(folder, trial)
    moments = study(folder, trial)
    summary = dict(manifest=raw['manifest'], results=raw['sha256'])
    live = {}
    for backend in ('system', 'turnip'):
        times = live[backend] = {}
        for arm in ('current', 'arc'):
            groups = moments['groups'][backend][arm]
            measured = raw['data'][backend]['paced']
            fast = measured['fast'][arm]
            times[arm] = dict(all=groups['all'], fast=fast,
                              trains={name: {k: measured[name][arm][k] for k in
                                            ('submitted', 'over_period', 'past_next', 'past_first')}
                                      for name in plan.PATTERNS})
    summary['measured'] = live
    if trial == 'aligned':
        offsets = summary['offsets_ns'] = {}
        period = 10**9//120
        for _, backend, arm, index, records in runs(folder, trial):
            name = f'{backend}-1080-{index}-{arm}'
            log = (folder / f'{name}.err').read_text().splitlines()
            raw, = plan.reported(log, 'offset_ns')
            stamp = int(raw)
            r = records[4, 0]
            origin = -round((r['interval']+r['start_ms']+r['last_ms'])*10**6) % period
            delta = (origin - stamp + period//2) % period - period//2
            plan.require(1250000 <= stamp < 4100000 and abs(delta) < 500000, 'unverified trial origin')
            offsets[name] = stamp
    if trial not in ('guarded', 'aligned'):
        summary['shorter'] = report(replay(folder, include, tmp, trial))
    summary['guarded'] = report(replay(folder, include, tmp, trial, guard=True))
    return summary


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    modes = parser.add_subparsers(required=True, dest='mode')
    bench = modes.add_parser('clocks')
    bench.add_argument('adapter', type=Path)
    bench.add_argument('host', type=Path)
    driver = modes.add_parser('capture')
    driver.add_argument('folder', type=Path)
    driver.add_argument('include', type=Path)
    driver.add_argument('trial', choices=('continued', 'shorter', 'guarded', 'aligned'))
    args = vars(parser.parse_args())
    with tempfile.TemporaryDirectory() as tmp:
        evaluate = exercise_clocks if args.pop('mode') == 'clocks' else capture
        print(json.dumps(evaluate(**args, tmp=Path(tmp)), indent=2))
