"""Recover tick occupancy and lower bounds from each paired GPU plan. No display observations."""
import argparse
import csv
import json
import math
from pathlib import Path
from statistics import median
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import plan_score as plan

PERIOD = (10**9 // 120) / 1e6
LEAD = PERIOD + 2


def observe(row, prior=None):
    # The elapsed time from A to each slot, divided by the complete A to
    # B span, is also that slot's interpolation phase on this clock.
    slots, first, last = row['slots'], row['first_ms'], row['last_ms']
    plan.require(slots and 0 < row['phases'][0] < 1, 'a paced non-empty group is required')
    exact = (last - first) / PERIOD / (1 - row['phases'][0])
    span = round(exact)
    offsets = [p * span for p in row['phases'][:slots]]
    ticks = [round(t) for t in offsets] + [span]
    plan.require(abs(exact - span) < 1e-5 and all(abs(t - round(t)) < 1e-5 for t in offsets)
                 and all(a < b for a, b in zip([0] + ticks, ticks)), 'fractional tick')
    drift = 0.
    if prior:
        observed = row['interval'] + row['start_ms'] + last - prior['start_ms'] - prior['last_ms']
        # Group start and planner issue are separate clock reads. A preemption
        # can shift adjacent estimates in opposite directions. Verify tick
        # agreement independently and expose the largest discrepancy.
        drift = abs(observed - span * PERIOD)
        plan.require(round(observed / PERIOD) == span and drift < PERIOD / 16, 'different previous target')
    wait = row['ready_ms'] - row['start_ms']
    # Express the earliest first tick relative to the planned one. Earlier
    # groups stay fixed. Ignore command recording after the measured fence.
    def floor_for(delay):
        return max(1 - ticks[0], math.ceil((wait + delay - first) / PERIOD - 1e-6))

    unfilled = [k for k in range(1, span) if k not in ticks]
    return dict(slots=slots, span=span, drift=drift, empty=unfilled, short=row['ideal'] - slots,
                first=first, last=last, ready=wait, model=wait + LEAD, margin=first - wait,
                fence_first=first + PERIOD * floor_for(0), safe_first=first + PERIOD * floor_for(LEAD),
                safe_last=first + PERIOD * (floor_for(LEAD) + slots))


def report(rows):
    result = dict(groups=len(rows), max_clock_residual_us=round(max(r['drift'] for r in rows)*1000, 2),
                  gaps=sum(bool(r['empty']) for r in rows),
                  empty_ticks=sum(len(r['empty']) for r in rows),
                  below_target=sum(r['short'] > 0 for r in rows),
                  missing=sum(max(0, r['short']) for r in rows),
                  after_first=sum(r['ready'] > r['first'] for r in rows),
                  below_lead=sum(r['model'] > r['first'] for r in rows),
                  earlier=sum(r['safe_last'] < r['last'] - .001 for r in rows))
    for key in ('first', 'last', 'ready', 'model', 'margin', 'fence_first', 'safe_first', 'safe_last'):
        values = [r[key] for r in rows]
        result[key] = [round(stat(values), 4) for stat in (min, median, max)]
    return result


def runs(folder, trial):
    audit = plan.score(folder, trial)
    _, arms = plan.RUNS[trial]
    for backend, driver in [('system', 8), ('turnip', 18)]:
        order = arms if backend == 'system' else arms[::-1]
        for index, arm in enumerate((*order, *order[::-1])):
            path = folder / f'{backend}-1080-{index}-{arm}.csv'
            with path.open() as f:
                rows = plan.collect(csv.DictReader(f), driver)
            yield audit, backend, arm, index, rows


def study(folder, trial='continued'):
    data = {}
    events = []
    for audit, backend, arm, index, rows in runs(folder, trial):
        for p, name in enumerate(plan.PATTERNS, 4):
            train = data.setdefault(backend, {}).setdefault(arm, {}).setdefault(name, [])
            for n in range(24):
                row = observe(rows[p, n], rows.get((p, n-1)))
                train.append(row)
                if row['empty'] or row['short'] or row['margin'] < LEAD:
                    events.append([backend, arm, index, p, n, row['span'], row['empty'],
                                   row['short'], round(row['margin'], 4)])
    for arms in data.values():
        for labels in arms.values():
            labels['all'] = [r for seq in labels.values() for r in seq]
            for name, rows in labels.items():
                labels[name] = report(rows)
    return dict(manifest=audit['manifest'], results=audit['sha256'], groups=data,
                columns=['driver', 'arm', 'process', 'pass', 'period', 'span', 'empty_offsets',
                         'missing_inserts', 'margin_ms'], events=events)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('folder', type=Path)
    parser.add_argument('--trial', choices=plan.RUNS, default='continued')
    opts = parser.parse_args()
    print(json.dumps(study(opts.folder, opts.trial), indent=2))
