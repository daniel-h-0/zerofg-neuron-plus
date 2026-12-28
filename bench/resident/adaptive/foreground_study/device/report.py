#!/usr/bin/env python3
"""Check all four replay logs and compare owner, client and first-release times."""
from collections import defaultdict
from contextlib import redirect_stdout
from pathlib import Path
from statistics import median
import argparse
import math

SWAY = (0, -2, 4, 6, 8, 14)
SCHEDULES = ('00020104', '00030204', '05030206')


def cases(height, lattice, rails=False):
    for i, count in enumerate((2, 2, 3), start=1):
        for split in (0, 1):
            yield f'schedule_{i}', split, count
    for size in (2, 4):
        for kind in ('fixed', 'moving'):
            yield f'{kind}_{size}', 0, size - 1
    for dx in SWAY:
        yield f'sway_{dx}', 0, 1
    if height == 1080:
        yield 'strip', 0, 1
    if lattice:
        for kind in ('lattice', 'edit'):
            for gap in (2, 3, 4):
                yield f'{kind}_{gap}', 0, gap - 1
    if rails:
        for kind in ('rows', 'columns', 'gap', 'alias', 'edit'):
            for gap in ((2, 3, 4) if kind in ('rows', 'columns') else (3,)):
                yield f'rail_{kind}_{gap}', 0, gap - 1


def insert(table, key, value):
    if key in table:
        raise ValueError(f'duplicate {key}')
    table[key] = value


def check(condition, msg):
    if not condition:
        raise ValueError(msg)


def inspect(files, host=False):
    timing = defaultdict(list)
    sections = defaultdict(dict)
    decisions = defaultdict(set)
    frames = {}
    for file in files:
        with file.open(errors='replace') as src:
            for text in src:
                words = text.split()
                if len(words) < 4 or words[1] not in ('prior', 'candidate') or words[2] not in ('720', '1080'):
                    continue
                tag, arm, size, *data = words
                h = int(size)
                section = sections[h, arm]
                if tag == 'time':
                    name, split, rep, rt, service, first, mark, cut = data
                    split, rep, rt, service, first = map(int, (split, rep, rt, service, first))
                    check(0 < service <= rt and (int(cut) == 0 or name.startswith(('edit_', 'rail_edit_')) and int(cut) == 1),
                          f'invalid response {arm} {h} {name}')
                    decisions[h, arm, name, split].add(int(cut))
                    check(0 < first <= rt + 100000 if split else not first, 'invalid first reply')
                    timing[h, arm, name, split].append((rep, rt, service, first))
                elif tag == 'frame':
                    name, split, phase, crc = data
                    check(len(crc) == 8 and 0 <= int(crc, 16) < 2**32, 'invalid checksum')
                    insert(frames, (h, arm, name, int(split), int(phase)), crc)
                elif tag == 'sway':
                    dx, *values = data
                    row = tuple(map(float, values))
                    check(len(row) == 7 and all(math.isfinite(q) and q >= 0 for q in row), 'invalid score')
                    insert(section, ('sway', int(dx)), row)
                elif tag in ('lattice', 'rail'):
                    name, phase, cut, mae, edge, severe, near, alpha = data
                    row = (int(cut), float(mae), float(edge), int(severe), int(near), int(alpha))
                    check(all(math.isfinite(q) and q >= 0 for q in row), 'invalid lattice score')
                    insert(section, ('lattice', name, int(phase)), row)
                elif tag == 'split':
                    code, phase, rgb, alpha, peak = data
                    insert(section, ('split', code, int(phase)), tuple(map(int, (rgb, alpha, peak))))
                elif tag == 'panel':
                    name, phase, changed, inside, severe, alpha = data
                    insert(section, ('panel', name, int(phase)), tuple(map(int, (changed, inside, severe, alpha))))
                elif tag in ('strip', 'result'):
                    insert(section, (tag,), tuple(map(float if tag == 'strip' else int, data)))

    # Historical runs have 114 frames before lattice, then 162 before stripes.
    lattice = any(key[2].startswith(('lattice_', 'edit_')) for key in frames)
    rails = any(key[2].startswith('rail_') for key in frames)
    expected_frames = set()
    expected_timings = set()
    reps = set()
    for h in (720, 1080):
        for arm in ('prior', 'candidate'):
            section = sections[h, arm]
            check(len(section) == 22 + int(h == 1080) + 12 * lattice + 18 * rails, f'incomplete replay {h} {arm}')
            defects = aliased = 0
            for name, split, count in cases(h, lattice, rails):
                if not host:
                    key = (h, arm, name, split)
                    expected_timings.add(key)
                    samples = timing[key]
                    reps.add(len(samples))
                    check(samples and [r[0] for r in samples] == list(range(1, len(samples) + 1)),
                          f'missing or out-of-order timing {key}')
                bad = False
                for phase in range(1, count + 1):
                    ident = (h, arm, name, split, phase)
                    expected_frames.add(ident)
                    if split:
                        code = SCHEDULES[int(name[-1]) - 1]
                        rgb, alpha, peak = section['split', code, phase]
                        different = frames[ident] != frames[h, arm, name, 0, phase]
                        check(not alpha and bool(rgb) == different == bool(peak), f'split mismatch {ident}')
                        check(not different or arm == 'prior' and count == 2, f'wrong phase {ident}')
                        bad |= different
                        if different:
                            print('split mismatch', h, arm, code, phase, rgb, 'pixels, peak', peak)
                    if name.startswith(('moving_', 'fixed_')):
                        changed, inside, severe, alpha = section['panel', name, phase]
                        check(not alpha and 0 <= inside <= changed and 0 <= severe <= changed, f'panel {ident}')
                        check(not changed or arm == 'prior' and name.startswith('fixed_'), f'panel error {ident}')
                        aliased += inside
                    if name.startswith(('lattice_', 'edit_', 'rail_')):
                        cut, mae, edge, severe, near, alpha = section['lattice', name, phase]
                        check(not alpha and 0 <= near <= severe <= h * h * 16 // 9, f'lattice score {ident}')
                        check(cut in (0, 1) and (not cut or name.startswith(('edit_', 'rail_edit_'))), f'false cut {ident}')
                        if not host:
                            check(decisions[key] == {cut}, f'inconsistent cut {ident}')
                        if arm == 'candidate' and name in ('lattice_2', 'lattice_3'):
                            check(mae < .5 and severe < h * 2 and near < h / 3, f'lattice regressed {ident}')
                        if arm == 'candidate' and name.startswith(('rail_rows_', 'rail_columns_')):
                            old = sections[h, 'prior']['lattice', name, phase]
                            bound = 4 if name.startswith('rail_rows_') else 1
                            check(bound*mae <= old[1] and bound*severe <= old[3], f'band fit regressed {ident}')
                        if arm == 'candidate' and (name == 'lattice_4' or
                                                   name.startswith(('edit_', 'rail_edit_', 'rail_gap_', 'rail_alias_'))):
                            ref = (h, 'prior', name, split, phase)
                            old = sections[h, 'prior']['lattice', name, phase]
                            check(frames[ident] == frames[ref] and cut == old[0], f'edit or unresolved alias changed {ident}')
                defects += bad
            check(defects == 2 * (arm == 'prior') and bool(aliased) == (arm == 'prior'),
                  f'insensitive or regressed {h} {arm}')
            check(section['result',] == (0, defects, aliased), f'failed replay {h} {arm}')
            print('complete', h, arm, 'mismatched custom schedules', defects, 'bad fixed pixels', aliased)
            if h == 1080:
                distinct, error, good, good_error, wrong, wrong_error, mae, severe = section['strip',]
                check(distinct > 0 and 2 * good_error < wrong_error, f'insensitive strip {arm}')
                print(f'strip {arm} references differ by {int(distinct)} pixels, {int(error)} RGB. '
                      f'Clipped misses {int(good)} pixels, {int(good_error)} RGB. '
                      f'Unclipped misses {int(wrong)} pixels, {int(wrong_error)} RGB')
        print('dx whole0 whole1 interior0 interior1 severe0 severe1')
        for dx in SWAY:
            a = sections[h, 'prior']['sway', dx]
            b = sections[h, 'candidate']['sway', dx]
            check(not a[-1] and not b[-1], 'foreground alpha changed')
            print(dx, *(round(q, 5) for q in (a[0], b[0], a[1], b[1])), int(a[4]), int(b[4]))
        if lattice:
            print('name phase cut0 cut1 whole0 whole1 edge0 edge1 severe0 severe1 edge_bad0 edge_bad1')
            for name, split, count in cases(h, True, rails):
                if not name.startswith(('lattice_', 'edit_', 'rail_')):
                    continue
                for phase in range(1, count + 1):
                    arms = [sections[h, arm]['lattice', name, phase] for arm in ('prior', 'candidate')]
                    print(name, phase, *[round(v, 5) for pair in zip(*arms) for v in pair][:-2])
    check(set(frames) == expected_frames, 'missing or unexpected frames')
    check(set(timing) == expected_timings and len(reps) == int(not host), 'unexpected samples')
    if not host:
        print('height name split n owner0_ms owner1_ms owner_percent rtt0_ms rtt1_ms '
              'p90_owner0_ms p90_owner1_ms first0_ms first1_ms')
        for h, name, split in sorted({(h, n, s) for h, _, n, s in timing}):
            arms = []
            for arm in ('prior', 'candidate'):
                rep, rt, service, first = zip(*timing[h, arm, name, split])
                p90 = sorted(service)[math.ceil(len(service) * .9) - 1]
                arms.append((median(service), median(rt), p90, median(first)))
            a, b = arms
            row = [a[0]/1e6, b[0]/1e6, 100*(b[0]/a[0]-1)]
            row.extend(v/1e6 for pair in zip(a[1:], b[1:]) for v in pair)
            print(h, name, split, len(rep), *(round(q, 5) for q in row))
    return frames


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--host', action='store_true')
    mode.add_argument('--reference-dir', type=Path, help='also require identical CRCs to host logs in this directory')
    parser.add_argument('logs', nargs='+', type=Path)
    args = parser.parse_args()
    # Check the host traces with the same parser, but print one set of
    # scores. Summing two identical tables would double the bad pixels.
    with redirect_stdout(None):
        baseline = inspect(sorted(args.reference_dir.glob('*.log')), True) if args.reference_dir else None
    observed = inspect(args.logs, args.host)
    if baseline is not None:
        check(baseline.keys() == observed.keys(), 'different host and worker fixture sets')
        different = [k for k, v in baseline.items() if observed[k] != v]
        check(not different, f'host versus worker CRC mismatches {different}')
        print(len(observed), 'frame CRCs match the independent scalar runs')
