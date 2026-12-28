"""Validate and measure changing-angle and cadence replays offline."""
import argparse
import csv
import hashlib
import json
import math
from pathlib import Path
import re
from statistics import median

from device_score import ARMS, FILTERED_MODULES, METRICS, require, signed
from worker_score import PERIODS, TIMES, quality, summarize

MANIFEST = '0cf8cc2196f3c88cec2c4caee97b10f278ce5ff9b347d9a18435708bdafc18c2'
INPUT = '0fec647b3478dce51a1e221cd513de4bc0589ad25a088a986deddab962404ffe'


# Pinned roles for the continuation experiment. Its control is the exact
# camera-enabled binary from the earlier sweep, with unchanged truth.
FOLLOW_MANIFEST = 'f274e975ded54fef8caf2ac69aeb891733f06f875c11d1a5b16cf980ffab67b2'
FOLLOW_MODULES = '80927a96eada8ce18cc220cc2771bcd637114698ec653fc87278bb09787ff85b'
CAMERA = '06e6e421c863f3d0536f715901e26fd5c142ce39f9d80ea4717cd84c7e9392f1'
PRIOR = dict(system='9bb62f33c826a07b164b1c0f89f2c0f6d9feca1304747e03ace5bb24f52b209e',
             turnip='50b0e06312b35556808ac06fb22611f306a978e2ef21e2136c71894c032a5cff')


FOLD_MANIFEST = '6f4ea297fb7bc7823befcc9caa6a8cdaeb989bd60cc2b8a234ea76f4c59207f7'
FOLD_MODULES = '0cc39182047e9fdebc48d1ab553100a9b47f9a427c2deb460dccb7c8efd8ff10'
CONTINUATION = '69ab555f44e3c857347a5be94cf5ff73397c7bcd3a3258d746172b14dcf744d8'
REPAIRED = dict(system='62f046a180a23345746e49840e214c0dccddd3150e45ef45a506e925c8f891fc',
                turnip='4ff3d192e96d75b357564b7d4678beae902312ca84bb58e283eab7944f08ebb3')


def verify_shaders(seen, modules, arm):
    extra = set(modules['arc'].values())
    if 'follow' in modules:
        warm = set(modules['follow'].values())
        require(len(extra) == len(warm) == 5 and not warm & extra, 'ambiguous shader set')
        if 'fold' in modules:
            folded = set(modules['fold'].values())
            require(len(folded) == 7 and len(folded & warm) == 3 and not extra & folded, 'ambiguous border')
            require(seen & (extra | warm | folded) == (folded if arm == 'arc' else warm), 'wrong border branch')
        else:
            require(seen & (extra | warm) == (warm if arm == 'arc' else extra), 'wrong continuation branch')
    else:
        require(seen & extra == (extra if arm == 'arc' else set()), 'wrong camera branch')


def at(period):
    return period % 12 if period % 12 < 6 else 12 - period % 12


def positive(text):
    value = float(text)
    require(math.isfinite(value) and value > 0, 'bad elapsed time')
    return value


def reported(log, prefix):
    return [s.partition('=')[2] for s in log if s.startswith(prefix+'=')]


def diagnose(log, elapsed):
    memory, = reported(log, 'staging_type')
    match = re.fullmatch(r'(\d+) flags=(\d+) cached=([01])', memory)
    require(match and bool(int(match[2]) & 8) == bool(int(match[3])), 'memory flags')
    headers = {}
    for key in ('create_resize_ms', 'source_ms', 'measure_ms'):
        raw, = reported(log, key)
        headers[key] = positive(raw)
    staging = {}
    for key, count, fields in [('staging', 24, ('transfer', 'copy', 'crc', 'grade')),
                               ('mapped', 2, ('mapped_crc', 'mapped_grade'))]:
        rows = reported(log, key)
        for n, line in zip(range(count), rows, strict=True):
            record, *values = line.split(',')
            require(n == int(record), key)
            for name, value in zip(fields, values, strict=True):
                staging.setdefault(name, []).append(positive(value))
    passes = []
    for i, line in zip(range(3), reported(log, 'pass_ms'), strict=True):
        index, elapsed_ms = line.split(',')
        require(i == int(index), 'run order')
        passes.append(positive(elapsed_ms))
    account = headers['measure_ms'] - sum(passes) - headers['source_ms'] - headers['create_resize_ms']
    require(account > -.001 and elapsed * 1000 >= headers['measure_ms'], 'inconsistent elapsed time')
    return dict(flags=int(match[2]), cached=bool(int(match[3])), process_ms=round(elapsed*1000, 6), **headers,
                passes=passes, staging_ms={k: round(median(v), 6) for k, v in staging.items()},
                direct_ms=[round(crc+grade, 6) for crc, grade in zip(staging['mapped_crc'], staging['mapped_grade'])],
                copied_ms=[round(sum(staging[field][k] for field in ('copy', 'crc', 'grade')), 6) for k in range(2)])


def collect(records, grades, driver):
    frames, times = {}, {}
    expected = [(p, n) for p in range(3) for n in range(PERIODS)]
    for (p, n), row in zip(expected, records, strict=True):
        hz = 60 if p == 2 and 6 <= n < 14 else 30
        require([int(row[k]) for k in ('driver', 'pass', 'period', 'a', 'b', 'hz')]
                == [driver, p, n, at(n), at(n+1), hz], 'source order')
        plan, slots = int(row['plan']), int(row['slots'])
        require(plan in range(4) and slots == (plan if p == 2 else 3), 'planner decision')
        phases = tuple(float(row[f't{k}']) for k in (1, 2, 3))
        require(p == 2 or phases == (.25, .5, .75), 'fixed interpolation times')
        used = (0., *phases[:slots], 1.)
        require(all(x < y for x, y in zip(used, used[1:])) and all(t == 0 for t in phases[slots:]), 'phase order')
        t = {k: float(row[k]) for k in TIMES}
        require(all(math.isfinite(v) and v >= 0 for v in t.values()) and t['gpu_ms'] > 0, 'bad timestamp')
        require(t['ready_ms'] >= t['start_ms'] + t['record_ms'], 'inverted times')
        checks = tuple(row[f'p{k}'] for k in (1, 2, 3))
        if p:
            require(checks == (tuple(grades[n, k][0] for k in (1, 2, 3))
                               if p == 1 and n == PERIODS - 1 else ('00000000',)*3), 'paced tail mismatch')
            times[p, n] = dict(**t, plan=plan, slots=slots, hz=hz, phases=phases)
        else:
            for k, crc in enumerate(checks, 1):
                value = grades[n, k]
                require(value[0] == crc, 'grade identity')
                frames[0, n, k] = value
    return frames, times


def process(folder, backend, index, arm, files, modules, packet):
    base = folder / f'{backend}-1080-{index}-{arm}'
    info = json.loads(base.with_suffix('.json').read_bytes())
    require(info['result'] == 0 and info['app'] == files[arm+'-1080'] and info['driver'] == backend, 'app identity')
    log = base.with_suffix('.err').read_text().splitlines()
    driver, version = (8, 2150252597) if backend == 'system' else (18, 109457507)
    require(any(line.startswith(f'driver={driver} version={version} ') for line in log), 'unqualified driver')
    seen = set(reported(log, 'module'))
    stages = ('df_cam', 'df_clean_t_rgba8', 'df_final_phase_rgba8', 'df_final_rgba8')
    require(not seen.intersection(modules['ordinary'].values()) and all(modules['base'][s] in seen for s in stages),
            'unqualified branch')
    verify_shaders(seen, modules, arm)
    require(reported(log, 'frame') == [f'{i},{crc}' for i, crc in enumerate(packet['frames'])], 'unmatched input')
    grades = {}
    for key, line in zip(((i, j) for i in range(PERIODS) for j in (1, 2, 3)), reported(log, 'grade'), strict=True):
        n, k, crc, *stats = line.split(',')
        require((int(n), int(k)) == key and all(x.isdecimal() for x in stats), 'grade key')
        grades[key] = crc, dict(zip(METRICS, map(int, stats), strict=True))
    with base.with_suffix('.csv').open() as stream:
        frames, timing = collect(list(csv.DictReader(stream)), grades, driver)
    return dict(frames=frames, times=timing, diagnostics=diagnose(log, info['elapsed']))


def profile(runs, p, periods):
    rows = [run['times'][p, n] for run in runs for n in periods]
    report = summarize(rows)
    report['requested'] = sum(q['slots'] for q in rows)
    report['past_period'] = sum(q['ready_ms'] > 1000/q['hz'] for q in rows)
    report['past_first_insert'] = sum(q['slots'] > 0 and q['ready_ms'] > 1000*q['phases'][0]/q['hz'] for q in rows)
    return report


def score(folder, *, follow=False, fold=False):
    require(not (follow and fold), 'choose one sweep')
    pin = FOLD_MANIFEST if fold else FOLLOW_MANIFEST if follow else MANIFEST
    files = {name: sha for sha, name in
             (line.split() for line in signed(folder / 'SHA256SUMS', pin).decode().splitlines())}
    packet = json.loads(signed(folder / 'worker2-angles.json', INPUT))
    require(packet['source'] == files['clip-1080.gz'], 'wrong packet')
    # Earlier packets retained the confirmed camera manifest under its older filename.
    camera = 'arc6-modules.json' if fold else 'arc3-modules.json'
    modules = json.loads(signed(folder / camera, FILTERED_MODULES))
    if follow or fold:
        require(files['current-1080'] == (CONTINUATION if fold else CAMERA), 'changed sweep control')
        trial = json.loads(signed(folder / 'follow5-modules.json', FOLLOW_MODULES))
        require(all(modules[k] == trial[k] for k in ('base', 'ordinary')), 'changed baseline shaders')
        modules['follow'] = trial['arc']
    if fold:
        trial = json.loads(signed(folder / 'fold2-modules.json', FOLD_MODULES))
        require(all(modules[k] == trial[k] for k in ('base', 'ordinary')), 'changed border shaders')
        modules['fold'] = trial['arc']
    result = {}
    digest = hashlib.sha256()
    for backend, schedule in [('system', [*ARMS, *reversed(ARMS)]), ('turnip', [*reversed(ARMS), *ARMS])]:
        runs, frames = {k: [] for k in ARMS}, {}
        for index, arm in enumerate(schedule):
            row = process(folder, backend, index, arm, files, modules, packet)
            require(frames.setdefault(arm, row['frames']) == row['frames'], 'inconsistent fresh processes')
            for key in ('frames', 'times'):
                digest.update(json.dumps(sorted(row[key].items()), sort_keys=True, separators=(',', ':')).encode())
            runs[arm].append(row)
        data = result[backend] = {}
        if follow or fold:
            for arm in ARMS:
                raw = json.dumps(sorted(frames[arm].items()), sort_keys=True, separators=(',', ':')).encode()
                data[arm + '_sha256'] = hashlib.sha256(raw).hexdigest()
            require(data['current_sha256'] == (REPAIRED if fold else PRIOR)[backend], 'control drift')
            require(not fold or frames['current'] == frames['arc'], 'changed protected edge')
        for label, periods in [('initial', (0,)), ('first_turn', range(1, 6)), ('reversals', (6, 12, 18)),
                               ('steady', range(1, PERIODS)), ('all', range(PERIODS))]:
            data[label] = dict(images=quality(frames['current'], frames['arc'], 0, periods),
                               **{arm: profile(runs[arm], 1, periods) for arm in ARMS})
        for arm in ARMS:
            attempts = runs[arm]
            cells = {name: profile(attempts, 2, periods) for name, periods in
                     [('start', range(6)), ('fast', range(6, 14)), ('slower', range(14, 24))]}
            cells['schedules'] = [[run['times'][2, n]['plan'] for n in range(24)] for run in attempts]
            cells['diagnostics'] = [run['diagnostics'] for run in attempts]
            data['adaptive_'+arm] = cells
    result['sha256'] = digest.hexdigest()
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('folder', type=Path)
    group = parser.add_mutually_exclusive_group()
    group.add_argument('--fold', action='store_true', help='verify exact preservation on the protected border sweep')
    group.add_argument('--follow', action='store_true', help='use the pinned camera continuation sweep')
    print(json.dumps(score(**vars(parser.parse_args())), indent=2))
