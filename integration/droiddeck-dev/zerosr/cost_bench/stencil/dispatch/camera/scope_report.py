"""Validate the holdout and compare measured timestamp overhead against each matching shader."""
import argparse
from collections import Counter
import csv
import hashlib
import json
import math
from pathlib import Path

from scope_probe import ARMS, HERE, PACKET, PAIR, build, require, verify
from lens_report import historical_digest
from vote_probe import PAIR as PRIOR
from vote_report import DRIVERS, rw1
from scores import timing
import halo_report

STAGES = ('crop', 'down', 'down', 'up', 'patch', 'patch', 'dense', 'dense', 'final', 'clean',
          'clist', 'cut', 'camera', 'halo', 'alt')


def read_votes(lines, h):
    count = 160 if h == 720 else 45
    require(len(lines) == count, 'vote capture count')
    fresh = 0
    for i, line in enumerate(lines):
        parts = line.split()
        require(len(parts) == 7 and parts[:3] == ['camera', str(i), '0'], 'vote capture order')
        full, winner, excluded, crc = map(int, parts[3:])
        if h == 720:
            reset = i % 8 in (0, 4, 6)
        else:
            reset = i % 11 in (0, 6, 9) if i < 33 else i == 33 or i >= 39
        require(full == int(reset), 'unexpected vote coverage')
        require(excluded == (162 if h == 720 else 328) * full, 'overlap bound')
        require(0 <= crc < 2**32 and 0 <= winner < 2**32 and
                (not winner or (~winner & 1023) < 625), 'winner or checksum')
        fresh += full
    return dict(winners=count, fresh=fresh, votes=625 * fresh,
                digest=hashlib.sha256(('\n'.join(lines) + '\n').encode()).hexdigest())


def parse(line, row):
    # One entry per dispatched group of workgroups. All times are inclusive
    # of the waits, fills and other commands since the preceding timestamp.
    parts = line.split()
    prefix = ['span', row['id'], row['round'], row['arm']]
    require(len(parts) > 7 and parts[:4] == prefix, 'missing or unordered span')
    tick, total, tail = float(parts[4]), int(parts[5]), int(parts[-1])
    require(math.isfinite(tick) and tick > 0 and 0 < total < 2**64 and 0 <= tail <= total, 'timestamp range')
    require(abs(total * tick - float(row['ms'])) <= 1e-7, 'different pair duration')
    schedule, groups, fine, stages = [], Counter(), Counter(), Counter()
    previous = 1
    n = int(row['factor'])
    for field in parts[6:-1]:
        phase, stage, x, y, z, ticks = map(int, field.split(':'))
        require(phase in (previous, previous + 1) and phase < n and
                0 <= stage < len(STAGES) and 0 <= ticks <= total, 'bad dispatch span')
        require((x, y, z) == (0, 0, 0) if stage == 9 else min(x, y, z) > 0, 'dispatch grid')
        require(stage != 12 or (x, y, z) == (625, 1, 1), 'camera grid')
        previous = phase
        key = STAGES[stage]
        groups[key] += ticks
        stages[phase, key] += 1
        if key == 'up':
            fine.clear()
        if key in ('up', 'patch', 'dense'):
            fine['finest_' + key] += ticks
        schedule.append((phase, stage, x, y, z))
    require(sum(groups.values()) + tail == total, 'incomplete timestamp coverage')
    require(stages[1, 'camera'] == 1 and stages[1, 'cut'] == 2, 'missing flow or cut')
    for phase in range(1, n):
        for name in ('final', 'clean'):
            require(stages[phase, name] == 1, 'missing picture stage')
    require(all(phase == 1 or STAGES[stage] in ('final', 'clean', 'clist', 'halo')
                for phase, stage, *_ in schedule), 'repeated flow work')
    groups['tail'] = tail
    groups.update(fine)
    return tick, tuple(schedule), {k: v * tick for k, v in groups.items()}


def paired(records, first, second, key):
    sample = []
    for pair, values in records.items():
        a, b = values[first], values[second]
        sample.append((a[key], b[key], int(b['slot'] < a['slot'])))
    return timing(sample)


def breakdown(lines, rows, host):
    # CSV has one record per phase. A span covers a whole source pair.
    pairs = [r for r in rows if r['phase'] == '1']
    marked = [r for r in pairs if r['arm'] in ARMS[2:]]
    require(len(lines) == len(marked), 'missing traces')
    records, shapes = {}, {}
    tick_size = None
    schedule = hashlib.sha256()
    for row in pairs:
        key = (int(row['id']), int(row['round']))
        record = records.setdefault(key, {})
        record[row['arm']] = dict(slot=int(row['slot']), ms=float(row['ms']), factor=int(row['factor']))
    for line, row in zip(lines, marked, strict=True):
        tick, shape, groups = parse(line, row)
        if tick_size is None:
            tick_size = tick
        require(tick == tick_size, 'clock change')
        i = int(row['id'])
        require(shapes.setdefault(i, shape) == shape, 'different dispatch sequence')
        schedule.update((str(i) + ' ' + repr(shape) + '\n').encode())
        records[i, int(row['round'])][row['arm']].update(groups)
    result = dict(spans=len(marked), schedule=schedule.hexdigest())
    if host:
        return result
    result['ns_per_tick'] = round(tick_size * 1e6, 6)
    warm = {k: v for k, v in records.items() if k[1] in (1, 2)}
    for a, b in zip(PAIR, ARMS[2:], strict=True):
        extra = paired(warm, a, b, 'ms')
        for r, name in ((0, 'first'), (3, 'retry')):
            extra[name] = paired({k: v for k, v in records.items() if k[1] == r}, a, b, 'ms')['paired']
        result[a + '_overhead'] = extra
    for n in (0, 2, 3, 4):
        group = {k: v for k, v in warm.items() if n == 0 or v['whole']['factor'] == n}
        names = sorted({key for v in group.values() for key in v['trace']} - {'slot', 'factor'})
        table = {}
        for name in names:
            sample = [(r['trace'].get(name, 0), r['clock'].get(name, 0), int(r['clock']['slot'] < r['trace']['slot']))
                      for r in group.values()]
            stats = timing(sample)
            table[name] = {k: stats[k] for k in ('before', 'after', 'paired', 'p90_before', 'p90_after')}
        result[str(n) if n else 'all'] = table
    return result


def cell(path, driver, height, read=False):
    host = driver == 'host'
    require(host or not read, 'vote capture is host only')
    with path.open() as stream:
        rows = list(csv.DictReader(stream))
    labels = PAIR if read else ARMS
    kind = 'real' if height == 720 else 'rw1'
    refs = rw1(driver) if height == 1080 else None
    result = halo_report.score(rows, driver, height, kind, arms=labels, rw1=refs, periods=True)
    logs = path.with_suffix('.err').read_text().splitlines()
    num, version = DRIVERS[driver]
    require(logs and logs[0].startswith(f'driver={num} ' + (f'version={version} ' if version else '')), 'driver')
    require(logs[-len(labels):] == [f'{name} stages=01' for name in labels], 'Vulkan diagnostics or camera')
    lines = logs[1:-len(labels)]
    if read:
        result['votes'] = read_votes(lines, height)
    else:
        result['profile'] = breakdown(lines, rows, host)
    if host:
        baseline = HERE.parent / 'whole-software.json'
        require(build.digest(baseline) == 'f22e04046757091ff8674b11fa74dfe834585a89d5778cc305386f3c66c31db8',
                'changed host reference')
        targets = [r for r in json.loads(baseline.read_text()) if r['height'] == height]
        require(len(targets) == 1 and historical_digest(rows, PRIOR) == targets[0]['digest_without_timings'],
                'changed host output')
    else:
        # Instrumented arms must be compared to their own unmarked twins.
        for name in ARMS[2:]:
            del result[name]
        result['sha256'] = build.digest(path)
        result['timings_sha256'] = build.digest(path.with_suffix('.err'))
    return result


def analyze(root, host=False):
    verify()
    if host:
        return [cell(root / f'scope-{mode}-{h}.csv', 'host', h, mode == 'read')
                for h in (720, 1080) for mode in ('read', 'host')]
    manifest = root / 'SHA256SUMS'
    require(build.digest(manifest) == PACKET, 'packet identity')
    hashes = dict(line.split()[::-1] for line in manifest.read_text().splitlines())
    result = []
    for driver in ('system', 'turnip'):
        for h in (720, 1080):
            path = root / f'{driver}-fg-{h}.csv'
            meta = json.loads(path.with_suffix('.json').read_text())
            require(meta['result'] == 0 and meta['app'] == hashes[f'fg-{h}'] and
                    meta['driver'] == driver, 'application identity')
            result.append(cell(path, driver, h))
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('--host', action='store_true')
    args = parser.parse_args()
    print(json.dumps(analyze(args.root, args.host), indent=2))
