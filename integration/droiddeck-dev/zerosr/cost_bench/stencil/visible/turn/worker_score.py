"""Score the guarded, offscreen 1080p adapter trial. No device interaction."""
import argparse
import csv
import hashlib
import json
import math
from pathlib import Path
from statistics import median

from device_score import ARMS, FILTERED_MODULES, METRICS, PACKET, require, signed

MANIFEST = '098e57bb13a2cf29c7586dd9f3d3a50a1b410402d20caf647fb81bb0f802ca56'
PERIODS = 24
TIMES = ('start_ms', 'record_ms', 'ready_ms', 'gpu_ms')
# Cold output CRCs from the independently retained two-endpoint device replay.
FIRST = {
    'system': (('77f2d3c0', 'bb638181', '19fe4849'), ('e8306f42', '110cbcb5', '27b135c6')),
    'turnip': (('996f370c', 'da0cdf02', 'cc42832f'), ('a2699ac7', 'c4e3bb25', 'c2e2f5ba')),
}


def process(folder, backend, index, arm, files, modules, packets):
    base = folder / f'{backend}-1080-{index}-{arm}'
    info = json.loads(base.with_suffix('.json').read_bytes())
    require(info['result'] == 0 and info['app'] == files[arm+'-1080'] and info['driver'] == backend, 'app identity')
    log = base.with_suffix('.err').read_text().splitlines()
    driver, version = (8, 2150252597) if backend == 'system' else (18, 109457507)
    require(any(line.startswith(f'driver={driver} version={version} ') for line in log), 'unqualified driver')
    seen = {line[7:] for line in log if line.startswith('module=')}
    stages = ('df_cam', 'df_clean_t_rgba8', 'df_final_phase_rgba8', 'df_final_rgba8')
    require(not seen.intersection(modules['ordinary'].values()) and all(modules['base'][s] in seen for s in stages),
            'unqualified branch')
    extra = set(modules['arc'].values())
    require(seen & extra == (extra if arm == 'arc' else set()), 'wrong camera branch')
    setup, = [float(s.split('=')[1]) for s in log if s.startswith('create_resize_ms=')]
    require(math.isfinite(setup) and setup > 0, 'bad startup time')
    grades = {}
    for line in log:
        if line.startswith('grade='):
            item, rev, u, v, w, phase, truth, *stats = line[6:].split(',')
            i, backward, k = map(int, (item, rev, phase))
            require(i in (1, 2) and backward in (0, 1) and k in (1, 2, 3), 'bad frame key')
            require(truth == packets[i]['target'][3-k if backward else k-1], 'unmatched truth')
            key = i, backward, (u, v, w), k
            require(key not in grades and all(v.isdecimal() for v in stats), 'duplicate or invalid grade')
            grades[key] = dict(zip(METRICS, map(int, stats), strict=True))
    with base.with_suffix('.csv').open() as stream:
        records = list(csv.DictReader(stream))
    frames, timings, used = {}, {}, set()
    measured = setup
    order = [(i, p, n) for i in (1, 2) for p in range(2) for n in range(PERIODS)]
    expected = list(FIRST[backend])
    if arm == 'current':
        expected[1] = (packets[2]['b'],)*3
    for row, (i, p, n) in zip(records, order, strict=True):
        require([int(row[k]) for k in ('driver', 'id', 'pass', 'period')] == [driver, i, p, n], 'reordered group')
        require(row['a'] == packets[i]['a'] and row['b'] == packets[i]['b'], 'input mismatch')
        times = {k: float(row[k]) for k in TIMES}
        require(all(math.isfinite(x) and x >= 0 for x in times.values()) and times['gpu_ms'] > 0, 'bad timestamp')
        require(times['ready_ms'] >= times['start_ms']+times['record_ms'], 'inverted fence times')
        plan = int(row['plan'])
        require(0 <= plan <= 3, 'invalid planner')
        checks = tuple(row[f'p{k}'] for k in (1, 2, 3))
        if p:
            timings[i, n] = dict(**times, plan=plan)
            if n == PERIODS-1:
                measured += PERIODS * 1000 / 30 + times['ready_ms']
            require(checks == (tuple(frames[i, n, k][0] for k in (1, 2, 3))
                               if n == PERIODS - 1 else ('00000000',)*3), 'paced run readback')
        else:
            measured += times['ready_ms']
            require(n or checks == expected[i-1], 'adapter disagrees with standalone')
            for k in (1, 2, 3):
                key = i, n % 2, checks, k
                used.add(key)
                frames[i, n, k] = checks[k-1], grades[key]
    require(used == set(grades), 'extra or missing grades')
    wall = info['elapsed'] * 1000
    require(math.isfinite(wall) and wall >= measured, 'invalid process duration')
    return dict(setup=setup, frames=frames, times=timings, process_ms=round(wall, 3),
                outside_ms=round(wall-measured, 3))


def summarize(rows):
    result = dict(groups=len(rows), plan=[sum(row['plan'] == k for row in rows) for k in range(4)])
    for key in TIMES:
        values = sorted(row[key] for row in rows)
        result[key] = dict(p50=round(median(values), 6), p95=values[math.ceil(.95*len(values))-1], worst=values[-1])
    result['late'] = [sum(row['ready_ms'] > slots*1000/120 for row in rows) for slots in range(1, 5)]
    return result


def quality(before, after, item, periods):
    keys = [(item, n, k) for n in periods for k in (1, 2, 3)]
    changed, worse = [], []
    for key in keys:
        if before[key] == after[key]:
            continue
        changed.append(key)
        require(before[key][0] != after[key][0], 'scores changed at identical CRC')
        losses = [k for k in METRICS[:6] if before[key][1][k] < after[key][1][k]]
        if losses:
            worse.append([*key[1:], losses])
    report = dict(phases=len(keys), changed=len(changed), losses=worse)
    if not changed:
        return report
    for arm, frames in zip(ARMS, (before, after), strict=True):
        stats = {k: sum(frames[key][1][k] for key in changed) for k in METRICS}
        stats['mae'] = round(stats['rgb'] / (3 * len(changed) * 1920 * 1080), 6)
        report[arm] = stats
    return report


def score(folder):
    files = {name: sha for sha, name in
             (line.split() for line in signed(folder / 'SHA256SUMS', MANIFEST).decode().splitlines())}
    packets = json.loads(signed(folder / 'arc3-packet.json', PACKET))['1080']
    modules = json.loads(signed(folder / 'arc3-modules.json', FILTERED_MODULES))
    result = {}
    digest = hashlib.sha256()
    for backend, schedule in [('system', [*ARMS, *reversed(ARMS)]), ('turnip', [*reversed(ARMS), *ARMS])]:
        runs, frames = {k: [] for k in ARMS}, {}
        for index, arm in enumerate(schedule):
            row = process(folder, backend, index, arm, files, modules, packets)
            require(frames.setdefault(arm, row['frames']) == row['frames'], 'inconsistent fresh processes')
            for key in ('frames', 'times'):
                digest.update(json.dumps(sorted(row[key].items()), sort_keys=True, separators=(',', ':')).encode())
            runs[arm].append(row)
        data = result[backend] = dict(setup={k: [r['setup'] for r in runs[k]] for k in ARMS})
        for field in ('process_ms', 'outside_ms'):
            data[field] = {k: [r[field] for r in runs[k]] for k in ARMS}
        for item, label in [(1, 'ordinary'), (2, 'yaw')]:
            cell = data[label] = {}
            for direction, start, step in [('all', 0, 1), ('initial', 0, PERIODS), ('steady', 1, 1),
                                           ('forward', 0, 2), ('reverse', 1, 2)]:
                periods = range(start, PERIODS, step)
                q = quality(frames['current'], frames['arc'], item, periods)
                require(item != 1 or not q['changed'], 'ordinary output changed')
                measures = {k: summarize([r['times'][item, n] for r in runs[k] for n in periods]) for k in ARMS}
                cell[direction] = dict(images=q, **measures)
    result['sha256'] = digest.hexdigest()
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('folder', type=Path)
    print(json.dumps(score(parser.parse_args().folder), indent=2))
