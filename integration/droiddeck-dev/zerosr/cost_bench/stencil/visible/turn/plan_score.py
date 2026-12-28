"""Validate fixed-source GPU-only scheduling comparisons. No display claims."""
import argparse
import csv
import hashlib
import json
import math
from pathlib import Path
import re
from statistics import median

from device_score import FILTERED_MODULES, require, signed
from sweep_score import FOLD_MODULES, FOLLOW_MODULES, INPUT, at, positive, reported

MANIFEST = 'e2e07c3c6d9b180b734c9fe50720a76fd425827820fa5c2d1af26960aa803b27'
RUNS = {
    'aligned': ('314e816f28c18dedbb9b06415f0fcf4930d97b8f6d00d715267412b9d67cbbb5', ('current', 'arc')),
    'guarded': ('604fec5a7e5f56ffd012c44677f97365111e2b84ba99ed86bb83bfd35aa6d3ad', ('current', 'arc')),
    'shorter': ('55ff22f9c621a81072644bbacac4b32c915b9606e4ef8f854f32d75bbe22d627', ('current', 'arc')),
    'continued': ('79e22433da777b802eb8eb20906f91550a9d692fd20601fd469aa3e23c3839f0', ('current', 'arc')),
    'drop': (MANIFEST, ('current', 'drop')),
    'even': ('1a6d058d0e52d9c86deddc3dd47739fa44201a0a153c3d8cd62d15b11c3af933', ('current', 'even')),
    'join': ('ea403d78b9adc1271f85b29f061d7c2ca5c7b8dd3f4e5edebd3763ba665cabcd', ('current', 'drop', 'join')),
}
TIMES = 'start_ms record_ms ready_ms gpu_ms first_ms last_ms'.split()
PATTERNS = ('transition', 'jitter30x4', 'jitter40x4', 'jitter40x3')


def schedule(p, n):
    pat = p % 4
    hz = 40 if pat >= 2 else (60 if pat == 0 and 6 <= n < 14 else 30)
    jitter = ((1100 if n % 2 else -1100) if pat else 0)
    return hz, jitter, 3 if pat == 3 else 4, int(p >= 4)


def collect(records, driver, periods=24):
    rows = {}
    work = ((p, n) for p in range(8) for n in range(periods))
    for row, (p, n) in zip(records, work, strict=True):
        hz, jitter, mult, paced = schedule(p, n)
        fields = 'driver pass period a b hz jitter_us mult paced'.split()
        require([int(row[k]) for k in fields] == [driver, p, n, at(n), at(n+1), hz, jitter, mult, paced],
                'driver, source or pacing drift')
        plan, slots, held, skipped = (int(row[k]) for k in ('plan', 'slots', 'held', 'skipped'))
        require(0 <= slots <= plan < mult and held in (0, 1), 'invalid group capacity')
        phases = tuple(float(row[f't{k}']) for k in (1, 2, 3))
        active = (0., *phases[:slots], 1.)
        require(all(a < b for a, b in zip(active, active[1:])) and not any(phases[slots:]), 'invalid schedule')
        t = {k: float(row[k]) for k in TIMES}
        require(all(math.isfinite(x) and x >= 0 for x in t.values()), 'bad duration')
        require(t['ready_ms']+1e-5 >= t['start_ms']+t['record_ms'] and t['gpu_ms'] > 0, 'bad fence')
        first, last = t['first_ms'], t['last_ms']
        if paced:
            require(0 < first <= last and (first < last) == bool(slots) and skipped == mult-1-slots, 'paced plan')
        else:
            require((slots, first, last, held, skipped) == (plan, 0, 0, 0, 0), 'implicit plan')
        crc = tuple(row[f'p{k}'] for k in (1, 2, 3))
        for k, value in enumerate(crc):
            require(re.fullmatch('[0-9a-f]{8}', value) and bool(int(value, 16)) == (n == periods-1 and k < slots),
                    'unexpected readback')
        rows[p, n] = dict(hz=hz, plan=plan, slots=slots, phases=phases, held=held, skipped=skipped, crc=crc,
                          ideal=min(mult, 120//hz)-1, interval=1000/hz+jitter/1000, **t)
    return rows


def shaders(backend, arm, modules, seen):
    prior = set(modules['arc'].values())
    expected = '51d41dbc,51d41dbc,51d41dbc'
    if 'fold' in modules:
        warm, folded = (set(modules[k].values()) for k in ('follow', 'fold'))
        require(len(prior) == len(warm) == 5 and len(folded) == 7 and
                len(folded & warm) == 3 and not prior & (warm | folded), 'ambiguous camera')
        camera = arm == 'arc' or modules.get('both', False)
        require(seen & (prior | warm | folded) == (folded if camera else set()), 'wrong camera')
        if camera:
            expected = '7c174f28,4b28238b,c43d91bb' if backend == 'system' else '200699e6,f46b1fb5,7bec013d'
    else:
        require(not seen & prior, 'unexpected camera')
    return expected


def process(folder, backend, index, arm, files, modules, packet):
    base = folder / f'{backend}-1080-{index}-{arm}'
    info = json.loads(base.with_suffix('.json').read_bytes())
    require(info['result'] == 0 and info['app'] == files[arm+'-1080'] and info['driver'] == backend, 'app identity')
    log = base.with_suffix('.err').read_text().splitlines()
    driver, version = (8, 2150252597) if backend == 'system' else (18, 109457507)
    require(any(line.startswith(f'driver={driver} version={version} ') for line in log), 'unqualified driver')
    seen = set(reported(log, 'module'))
    stages = ('df_cam', 'df_clean_t_rgba8', 'df_final_phase_rgba8', 'df_final_rgba8')
    require(all(modules['base'][s] in seen for s in stages)
            and not seen.intersection(modules['ordinary'].values()), 'shader drift')
    expected = shaders(backend, arm, modules, seen)
    require(reported(log, 'frame') == [f'{i},{v}' for i, v in enumerate(packet['frames'])], 'changed source')
    require(reported(log, 'fixed') == [f'{i},{expected}' for i in (0, 1)], 'forced control')
    elapsed, = reported(log, 'measure_ms')
    measured = positive(elapsed)
    subtotal = 0.
    for p, line in zip(range(8), reported(log, 'pass_ms'), strict=True):
        number, ms = line.split(',')
        require(int(number) == p, 'wrong pass')
        subtotal += positive(ms)
    require(subtotal < measured <= positive(info['elapsed'])*1000, 'elapsed time')
    with base.with_suffix('.csv').open() as stream:
        return collect(csv.DictReader(stream), driver)


def inserts(rows):
    # first_ms is relative to issue, ready_ms to the intended source time.
    # A group with no generated images has only a real-frame target.
    active = [x for x in rows if x['slots']]
    slack = [x['first_ms'] - (x['ready_ms'] - x['start_ms']) for x in active]
    return dict(active=len(active), missed=sum(s < 0 for s in slack),
                slack_ms=round(median(slack), 4) if active else None,
                worst_slack_ms=round(min(slack), 4) if active else None,
                worst_start_ms=round(max(x['start_ms'] for x in rows), 4),
                first_from_a_ms=round(median(x['interval'] + x['start_ms'] + x['first_ms']
                                          for x in active), 4) if active else None,
                first_target_ms=round(median(x['first_ms'] for x in active), 4) if active else None,
                last_from_b_ms=round(median(x['start_ms'] + x['last_ms'] for x in rows), 4))


def stats(runs, p, periods, continued=False):
    pairs = [(run[p, n], run.get((p, n+1))) for run in runs for n in periods]
    rows = [x for x, _ in pairs]
    planned = [''.join(str(run[p, n]['plan']) for n in periods) for run in runs]
    submitted = [''.join(str(run[p, n]['slots']) for n in periods) for run in runs]
    result = dict(groups=len(rows), capacity=planned, submitted=submitted,
                  inserts=sum(x['slots'] for x in rows), held=sum(x['held'] for x in rows),
                  over=sum(x['plan'] > x['ideal'] for x in rows),
                  under=sum(x['plan'] < x['ideal'] for x in rows),
                  missing=sum(x['slots'] < x['ideal'] for x in rows),
                  capacity_changes=sum(a != b for seq in planned for a, b in zip(seq, seq[1:])),
                  group_changes=sum(a != b for seq in submitted for a, b in zip(seq, seq[1:])),
                  ready_ms=round(median(x['ready_ms'] for x in rows), 4),
                  gpu_ms=round(median(x['gpu_ms'] for x in rows), 4),
                  worst_ready_ms=round(max(x['ready_ms'] for x in rows), 4),
                  over_period=sum(x['ready_ms'] > x['interval'] for x in rows),
                  next_available=sum(y is not None for _, y in pairs),
                  past_next=sum(y is not None and x['ready_ms'] > y['interval'] for x, y in pairs))
    if p >= 4:
        result.update(past_first=sum(x['ready_ms']-x['start_ms'] > x['first_ms'] for x in rows),
                      first_ms=round(median(x['first_ms'] for x in rows), 4),
                      target_ms=round(median(x['last_ms'] for x in rows), 4),
                      worst_target_ms=round(max(x['last_ms'] for x in rows), 4))
        if continued:
            result['first_insert'] = inserts(rows)
    return result


def score(folder, trial='drop'):
    manifest, order = RUNS[trial]
    files = {name: sha for sha, name in
             (line.split() for line in signed(folder / 'SHA256SUMS', manifest).decode().splitlines())}
    packet = json.loads(signed(folder / 'worker2-angles.json', INPUT))
    require(packet['source'] == files['clip-1080.gz'], 'wrong packet')
    continued = trial in ('continued', 'shorter', 'guarded', 'aligned')
    camera = 'arc6-modules.json' if continued else 'arc3-modules.json'
    modules = json.loads(signed(folder / camera, FILTERED_MODULES))
    if continued:
        modules['both'] = trial in ('shorter', 'guarded', 'aligned')
        for name, prefix, sha in [('follow', 'follow5', FOLLOW_MODULES), ('fold', 'fold2', FOLD_MODULES)]:
            trial_mods = json.loads(signed(folder / (prefix+'-modules.json'), sha))
            require(all(modules[k] == trial_mods[k] for k in ('base', 'ordinary')), 'changed dispatch')
            modules[name] = trial_mods['arc']
    result = {}
    digest = hashlib.sha256()
    for backend in ('system', 'turnip'):
        arms = order if backend == 'system' else tuple(reversed(order))
        runs = {arm: [] for arm in arms}
        for index, arm in enumerate((*arms, *reversed(arms))):
            row = process(folder, backend, index, arm, files, modules, packet)
            digest.update(json.dumps(sorted(row.items()), sort_keys=True, separators=(',', ':')).encode())
            runs[arm].append(row)
        result[backend] = {}
        for i, label in enumerate(('implicit', 'paced')):
            block = result[backend][label] = {}
            cells = [(name, k, range(24)) for k, name in enumerate(PATTERNS)]
            cells.extend([('fast', 0, range(6, 14)), ('recovery', 0, range(14, 24))])
            if continued:
                cells.extend([('first_' + name, k, range(1)) for k, name in enumerate(PATTERNS)])
            for name, k, periods in cells:
                block[name] = {arm: stats(runs[arm], i*4+k, periods, continued) for arm in order}
    return dict(manifest=manifest, data=result, sha256=digest.hexdigest())


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('folder', type=Path)
    parser.add_argument('--trial', choices=RUNS, default='drop')
    args = parser.parse_args()
    print(json.dumps(score(args.folder, args.trial), indent=2))
