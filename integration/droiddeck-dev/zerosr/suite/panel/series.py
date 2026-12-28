"""Reduce fresh panel, layer and sensor logs to comparable, hash-bound windows."""

import argparse
from collections import Counter
from hashlib import sha256
import json
from pathlib import Path
import re
import sys

import dock
import readback
import refresh

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import presentation


def intersection(result, stamps):
    """Count the intersection on each real source, never the minimum of the margins."""
    layer = set(stamps)
    counts = Counter()
    gaps = []
    linked = set()
    ages = []
    for frame in result['frames']:
        slots = [item for item in frame['slots'] if item['phase'] == 'real' and
                 item['status'] == 'unique_signal' and item['signal'] in layer]
        readback.require(len(slots) <= 1, 'ambiguous real endpoint')
        counts['layer_reals'] += len(slots)
        if not frame['flags'] & 1:
            continue
        counts['opportunities'] += 1
        exact = bool(slots)
        applied = frame['corrected'] == 1
        post = bool(frame['flags'] & 128)
        counts['exact'] += exact
        counts['corrected'] += exact and applied
        counts['motion'] += exact and post
        counts['both'] += exact and applied and post
        gaps.append(not (exact and applied))
        if not exact or not frame['producer']:
            continue
        signal = slots[0]['signal']
        readback.require(frame['producer'] <= signal, 'negative frame age')
        tag = (frame['frame'], frame['producer'])
        if tag in linked:
            counts['duplicated_labels'] += 1
            continue
        linked.add(tag)
        ages.append(signal - frame['producer'])
        counts['linked_locked'] += bool(frame['flags'] & 16)
        counts['linked_corrected'] += applied
        counts['linked_both'] += applied and post
        counts['guarded_locked'] += (frame['flags'] & 24) == 24
    readback.require(counts['opportunities'] == result['counts']['opportunities'],
                     'use a single active SR route')
    readback.require(counts['layer_reals'] == result['phases'].get('real', {}).get('layer_exact', 0),
                     'layer does not match source records')
    return dict(counts, unique_labels=len(linked), worst_without_correction=readback.longest(gaps),
                first_label_to_signal_ms=readback.millis(ages))


def source_runs(frames):
    """Follow new draws, including ones without a present signal. Allow no hidden gaps."""
    counts = Counter()
    depth = locked = longest = 0
    last = None
    for frame in frames:
        flags = frame['flags']
        if not flags & 1:
            continue
        counts['new'] += 1
        recorded = bool(flags & 128)
        counts['motion'] += recorded
        if not frame['producer']:
            counts['unlabelled'] += 1
            last = None
            depth = locked = 0
            continue
        if last is None:
            reason = 'start'
        elif frame['frame'] <= last['frame'] or frame['producer'] <= last['producer']:
            reason = 'nonincreasing'
        elif frame['frame'] != last['frame'] + 1:
            reason = 'skip'
            counts['skip_one'] += frame['frame'] == last['frame'] + 2
        elif frame['phase'] != (last['phase'] + 1) % 4:
            reason = 'phase_change'
        else:
            reason = 'next'
        counts[reason] += 1
        if reason != 'next':
            depth = locked = 0
        depth += 1
        longest = max(longest, depth)
        locked = (locked + 1) if flags & 16 else 0
        counts['last_four'] += depth >= 4
        counts['four_locked'] += locked >= 4
        counts['motion_with_four_locked'] += recorded and locked >= 4
        last = frame
    return dict(counts, longest=longest)


def sample(directory):
    hashes = {}

    def load(name):
        data = (directory / name).read_bytes()
        hashes[name] = sha256(data).hexdigest()
        return data.decode('utf-8')

    trace = load('trace.csv')
    period, layer, _ = presentation.timeline(load('ring'))
    result = readback.inspect(trace, int(load('start')), int(load('end')), layer, period)
    readback.require(len(result['modes']) == 1, 'changed route or dimensions')
    result['joint'] = intersection(result, layer)
    result['source_runs'] = source_runs(result['frames'])
    if any((directory / key).exists() for key in ('clock.ret', 'clock.csv')):
        readback.require(load('clock.ret').strip() == '0', 'refresh probe failed')
        result['refresh'] = refresh.join(load('clock.csv'), result, layer, period)
    if any((directory / key).exists() for key in ('start.edge', 'end.edge', 'sensors')):
        telemetry = dock.attach(result, trace, load('start.edge'), load('end.edge'), load('sensors'),
                                allow_thermal_only=True)
        result['thermal' if 'nonzero_battery_readings' in telemetry else 'power'] = telemetry
    # Hash the full join without publishing a potentially identifying raw trace.
    frames = json.dumps(result.pop('frames'), sort_keys=True, separators=(',', ':'), allow_nan=False)
    result['sha256'] = dict(hashes, frames=sha256(frames.encode()).hexdigest())
    result['period_ns'] = period
    return result


def reduce_series(root, windows):
    previous = 0
    result = {}
    for name in windows:
        readback.require(re.fullmatch('[a-zA-Z0-9_-]+', name) and name not in result, 'bad window name')
        data = sample(root / name)
        readback.require(data['start'] >= previous, 'overlapping or reordered windows')
        previous = data['end']
        result[name] = data
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', type=Path)
    parser.add_argument('labels', nargs='+', help='Window subdirectories in time order')
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    data = reduce_series(args.directory, args.labels)
    with args.out.open('x') as stream:
        json.dump(data, stream, indent=2, allow_nan=False)
        stream.write('\n')
