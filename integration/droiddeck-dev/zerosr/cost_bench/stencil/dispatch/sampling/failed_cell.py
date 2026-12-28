"""Inspect a rejected device cell. Never include its timings in the acceptance screen."""
import argparse
import csv
import json
import math
from pathlib import Path
from statistics import median

from sampling_probe import ARMS, build, packet, require
from sampling_report import DRIVERS, halo_report

PINS = {
    'loop': ('system', 720, '03', '527fa881bcf80ce76531a0bde9afc0551ed8138d8bc90380699caa0efd46dac1',
             'c0cb97c99328509ceffe3e7bf20a1d789f7fbb61a47b04de2e2075a4285a41af'),
}


def measure(times, arm, pairs):
    samples = []
    for i in range(pairs):
        for r in range(4):
            first, old = times[i, r, 'duo']
            second, trial = times[i, r, arm]
            samples.append((i, r, first < second, trial - old))
    warm = [(side, x) for _, r, side, x in samples if r in (1, 2)]
    average = [sum(x for j, _, _, x in samples if i == j) / 4 for i in range(pairs)]
    return dict(warm_ms=round(median(x for _, x in warm), 8), warm_faster=sum(x < 0 for _, x in warm),
                all_ms=round(median(average), 8), all_faster=sum(x < 0 for x in average),
                control_first_ms=round(median(x for side, x in warm if side), 8),
                trial_first_ms=round(median(x for side, x in warm if not side), 8),
                rounds_ms=[round(median(x for _, r, _, x in samples if r == k), 8) for k in range(4)])


def rejected(rows, study):
    driver, height, _, _, _ = PINS[study]
    arms = ARMS[study]
    controls, times, saved = [], {}, {}
    width = 16 * height // 9
    for start in range(0, len(rows), 4):
        group = rows[start:start + 4]
        require(len(group) == 4 and {row['arm'] for row in group} == set(arms), 'arm coverage')
        base = next(row for row in group if row['arm'] == 'duo')
        # Validate each original slot before passing the single reference
        # through the historical schedule and frame verifier.
        controls.append(dict(base, slot='0'))
        for slot, row in enumerate(group):
            i, r, p = (int(row[k]) for k in ('id', 'round', 'phase'))
            name = halo_report.order(i, r, slot, arms)
            require(list(row) == halo_report.scores.FIELDS['shaders'] and all(row.values()), 'fields')
            require(name == row['arm'] and int(row['slot']) == slot, 'arm order')
            require(all(row[k] == base[k] for k in list(base)[:9] + ['crcA', 'crcB', 'ref']), 'input')
            ms = float(row['ms'])
            require(math.isfinite(ms) and ms > 0 and
                    times.setdefault((i, r, name), (slot, ms)) == (slot, ms), 'timestamp or slot')
            values = tuple(int(row[k]) for k in ('result', 'changed', 'maximum', 'high'))
            crc, n, peak, high = values
            require(0 <= crc < 2**32 and 0 <= high <= n <= width * height and 0 <= peak <= 255
                    and bool(n) == bool(peak) and bool(n) == (row['result'] != row['ref']), 'counters')
            require(saved.setdefault((name, i, p), values) == values, 'inconsistent repeats')
    result = halo_report.score(controls, driver, height, 'synthetic', arms=('duo',))
    require(result['rounds'] == 4 and result['phases'] == 105 and result['pairs'] == 53, 'schedule')
    entries = result['rejected_cell'] = {}
    for arm in arms[1:]:
        records = [v for (name, _, _), v in saved.items() if name == arm]
        entries[arm] = dict(changed_phases=sum(n > 0 for _, n, _, _ in records),
                            changed_pixels=sum(n for _, n, _, _ in records),
                            maximum=max(m for _, _, m, _ in records),
                            high=sum(h for _, _, _, h in records),
                            **measure(times, arm, result['pairs']))
    require(any(r['changed_phases'] for r in entries.values()), 'expected an actual mismatch')
    return result


def analyze(root, study):
    driver, height, mask, csv_pin, log_pin = PINS[study]
    manifest = root / 'SHA256SUMS'
    require(build.digest(manifest) == packet(study), 'measured packet')
    hashes = dict(line.split()[::-1] for line in manifest.read_text().splitlines())
    app = f'fg-{height}'
    path = root / f'{driver}-{app}.csv'
    data = json.loads(path.with_suffix('.json').read_text())
    require(data['driver'] == driver and data['result'] == 0 and data['app'] == hashes[app], 'application')
    require(build.digest(path) == csv_pin and build.digest(path.with_suffix('.err')) == log_pin,
            'changed counter or diagnostic')
    log = path.with_suffix('.err').read_text().splitlines()
    code, version = DRIVERS[driver]
    require(log[0].startswith(f'driver={code} version={version} ') and
            log[1:] == [f'{a} stages={mask}' for a in ARMS[study]], 'stage or driver')
    with path.open() as src:
        result = rejected(list(csv.DictReader(src)), study)
    result.update(csv=csv_pin, log=log_pin)
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('study', choices=PINS)
    parser.add_argument('root', type=Path)
    args = parser.parse_args()
    print(json.dumps(analyze(args.root, args.study), indent=2))
