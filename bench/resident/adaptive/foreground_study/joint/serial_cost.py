#!/usr/bin/env python3
"""Model serial waiting from verified resident calls. This does not observe display timing."""
import argparse
from fractions import Fraction
from pathlib import Path

from app_witness import STAGES, check, read_expected, write_table


def sequence(cases):
    """Follow the packed pair indices, independent of log or JSON key order."""
    indexed = {}
    for key, case in cases.items():
        if key.count('_') != 2:
            raise ValueError('expected packed pair index')
        index = int(key.split('_')[1])
        if (index in indexed or key != f"pair_{index}_{case['gap']}" or
                case['gap'] not in (2, 3, 4) or type(case['continued']) is not bool or
                type(case['fps']) is not int or not 1 <= case['fps'] <= 240):
            raise ValueError('invalid pair index, cadence or continuation')
        indexed[index] = key
    if not indexed or set(indexed) != set(range(len(cases))):
        raise ValueError('expected consecutive pairs starting at zero')
    previous = None
    for i in range(len(cases)):
        key = indexed[i]
        case = cases[key]
        if case['continued'] and (previous is None or case['start'] != previous['start'] + 1 or
                                  any(case.get(k) != previous.get(k) for k in ('clip', 'seed', 'gap', 'fps'))):
            raise ValueError('broken source continuation')
        yield key, case
        previous = case


def milliseconds(ns):
    # Round only the published value. Debt and deadlines retain fractions of nanoseconds.
    return round(ns) / 1_000_000


def replay(cases, samples, reserve_ms=0):
    """One worker, no skipping. Reset on each new stream, arm, profile and repeat."""
    reserve = Fraction(str(reserve_ms)) * 1_000_000
    groups = {}
    for sample in samples:
        identity = tuple(sample[k] for k in ('height', 'cache', 'arm', 'repetition'))
        group = groups.setdefault(identity, {})
        key = sample['pair']
        if key in group:
            raise ValueError('duplicate call in a repetition')
        group[key] = sample
    for (height, cache, arm, rep), records in sorted(groups.items()):
        inputs = cases[str(height)]
        if records.keys() != inputs.keys():
            raise ValueError('incomplete call sequence')
        debt = Fraction(0)
        for key, case in sequence(inputs):
            s = records[key]
            if any(s[k] != case[k] for k in ('gap', 'fps', 'start', 'continued')):
                raise ValueError('timing does not match source metadata')
            if not case['continued']:
                debt = Fraction(0)
            period = Fraction(1_000_000_000, case['fps'])
            if not 0 <= reserve < period:
                raise ValueError('reserve must be nonnegative and shorter than every input period')
            call, trip, owner = (round(s[k + '_ms'] * 1_000_000) for k in ('call', 'trip', 'owner'))
            if not call >= trip >= owner > 0:
                raise ValueError('invalid call envelope')
            ticks = sum(s[k + '_ticks'] for k in STAGES)
            stamped = Fraction(ticks * 1_000_000_000, 19_200_000)
            total = debt + call + reserve
            excess = max(0, total - period)
            yield dict(height=height, cache=cache, arm=arm, repetition=rep, pair=key,
                       clip=case.get('clip', ''), start=case['start'], continued=case['continued'],
                       fps=case['fps'], gap=case['gap'], reserve_ms=milliseconds(reserve),
                       period_ms=milliseconds(period), call_ms=milliseconds(call),
                       trip_ms=milliseconds(trip), owner_ms=milliseconds(owner),
                       outside_owner_ms=milliseconds(call - owner),
                       owner_unstamped_ms=milliseconds(owner - stamped),
                       waiting_ms=milliseconds(debt), total_ms=milliseconds(total),
                       overage_ms=milliseconds(excess), waited=int(debt > 0),
                       call_over=int(call + reserve > period), serial_over=int(excess > 0))
            debt = excess


def summarize(rows):
    keys = ('height', 'fps', 'gap', 'cache', 'arm', 'reserve_ms')
    groups = {}
    for row in rows:
        groups.setdefault(tuple(row[k] for k in keys), []).append(row)
    for key, group in sorted(groups.items()):
        entry = dict(zip(keys, key), samples=len(group))
        for k in ('call_over', 'waited', 'serial_over'):
            entry[k] = sum(r[k] for r in group)
        for field in ('call', 'outside_owner', 'owner_unstamped', 'waiting', 'total', 'overage'):
            values = sorted(r[field + '_ms'] for r in group)
            for pct in (50, 95, 100):
                entry[f'{field}_p{pct}_ms'] = values[(len(values)*pct - 1)//100]
        yield entry


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('expected', type=Path)
    parser.add_argument('logs', type=Path, nargs='+')
    parser.add_argument('--samples', type=int, required=True)
    parser.add_argument('--expected-sha256')
    parser.add_argument('--reserve-ms', type=float, default=0,
                        help='also model this much additional serial work on every call')
    parser.add_argument('--calls', type=Path)
    parser.add_argument('--summary', type=Path)
    args = parser.parse_args()
    cases = read_expected(args.expected, args.expected_sha256)
    samples = check(cases, args.logs, args.samples)
    rows = list(replay(cases, samples))
    if args.reserve_ms:
        rows.extend(replay(cases, samples, args.reserve_ms))
    groups = list(summarize(rows))
    if args.calls:
        write_table(args.calls, rows)
    if args.summary:
        write_table(args.summary, groups)
    print('height fps gap cache arm reserve_ms samples call_over waited serial_over max_wait_ms max_overage_ms')
    for group in groups:
        print(*(group[k] for k in ('height', 'fps', 'gap', 'cache', 'arm', 'reserve_ms', 'samples',
                                   'call_over', 'waited', 'serial_over', 'waiting_p100_ms', 'overage_p100_ms')))


if __name__ == '__main__':
    main()
