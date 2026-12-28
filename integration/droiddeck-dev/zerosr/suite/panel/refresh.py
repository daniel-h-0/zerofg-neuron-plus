"""Compare exact Android presentation observations with sampled DRM refreshes."""

from bisect import bisect_left
from collections import Counter, defaultdict

from readback import require


def parse(raw):
    modes = {}
    samples = defaultdict(list)
    for line in raw.splitlines():
        kind, *fields = line.split(',')
        require(all(x.isascii() and x.isdecimal() and len(x) <= 20 for x in fields),
                'invalid refresh clock')
        values = [int(x) for x in fields]
        if kind == 'M':
            require(len(values) == 7 and not samples and values[0] not in modes,
                    'display mode list')
            crtc, width, height, rate, clock, htotal, vtotal = values
            require(0 < crtc < 2**32 and 0 < width <= htotal and 0 < height <= vtotal
                    and clock > 0, 'invalid active mode')
            modes[crtc] = (width, height, rate, clock, htotal, vtotal)
        elif kind == 'R':
            require(len(values) == 6 and values[0] in modes, 'refresh record')
            crtc, active, seq, t, begin, end = values
            require(active == 1 and seq < 2**64 and 0 < t <= end < 2**63 and 0 < begin <= end,
                    'inactive display or invalid clock')
            rows = samples[crtc]
            if rows:
                previous, stamp, _, last = rows[-1]
                require(seq > previous and t > stamp and begin >= last, 'counter regression')
            rows.append((seq, t, begin, end))
        else:
            raise ValueError('unknown refresh record')
    require(modes and set(samples) == set(modes), 'incomplete active display set')
    return modes, samples


def distribution(values):
    data = sorted(values)
    if not data:
        return {}
    return {name: round(data[round(q * (len(data) - 1))] / 1e6, 6)
            for name, q in (('min', 0), ('p05', .05), ('p50', .5), ('p95', .95), ('max', 1))}


def nearest(rows, ticks, t):
    """Never infer a timestamp from an unobserved refresh or an equal-distance tie."""
    n = bisect_left(ticks, t)
    if n == len(ticks):
        return None
    if t == ticks[n]:
        return n
    if not n or rows[n][0] != rows[n-1][0] + 1:
        return None
    left, right = t - ticks[n-1], ticks[n] - t
    if left == right:
        return None
    return n - int(left < right)


def runs(frames, confirmed, chains=None):
    """Require each output of a new draw on a different consecutive CRTC tick."""
    groups = defaultdict(Counter)
    labels = set()
    previous = {}

    def record(kind, guarded=False):
        if chains is None:
            return
        # Look across the boundary as well. Never bridge a recorded draw
        # that was skipped, incomplete, repeated or used another multiplier.
        key = str(n), kind
        series = chains.setdefault(str(n), {}).setdefault(kind, dict(n=0, segments=0, longest=0))
        last = previous.get(key)
        adjacent = last is not None and last[0] + 1 == index and last[1] + 1 == ticks[0]
        if guarded and adjacent:
            prior = frames[last[0]]
            adjacent = (frame['producer'] > prior['producer'] and
                        frame['frame'] == prior['frame'] + 1 and
                        frame['phase'] == (prior['phase'] + 1) % 4)
        length = last[2] + 1 if adjacent else 1
        previous[key] = index, ticks[-1], length
        series['n'] += 1
        series['segments'] += not adjacent
        series['longest'] = max(series['longest'], length)

    for index, frame in enumerate(frames):
        if not frame['flags'] & 1:
            continue
        slots = frame['slots']
        n = len(slots)
        if not n or slots[-1]['phase'] != 'real':
            continue
        expected = [f'generated_{i}' for i in range(1, n)] + ['real']
        if [s['phase'] for s in slots] != expected:
            continue
        c = groups[str(n)]
        c['attempts'] += 1
        ticks = [confirmed.get(s['signal']) if s['status'] == 'unique_signal' else None
                 for s in slots]
        if None in ticks:
            continue
        c['complete'] += 1
        if any(b != a + 1 for a, b in zip(ticks, ticks[1:])):
            continue
        c['consecutive'] += 1
        hit = frame['corrected'] == 1
        post = bool(frame['flags'] & 128)
        c['corrected'] += hit
        c['corrected_post'] += hit and post
        record('consecutive')
        if hit:
            record('corrected')
            if post:
                record('corrected_post')
        if not frame.get('producer'):
            continue
        label = frame['frame'], frame['producer']
        if label in labels:
            continue
        labels.add(label)
        c['linked'] += 1
        c['linked_corrected'] += hit
        c['linked_corrected_post'] += hit and post
        c['guarded_locked_corrected_post'] += hit and post and (frame['flags'] & 24) == 24
        if hit and post and (frame['flags'] & 24) == 24:
            record('guarded_locked_corrected_post', guarded=True)
    return {k: dict(v) for k, v in groups.items()}


def join(raw, result, layer, period):
    modes, samples = parse(raw)
    start, end = result['start'], result['end']
    require(0 < start < end and period > 0 and len(result['modes']) == 1, 'observation mode')
    dims = next(iter(result['modes'])).split('/')[-1]
    size = sorted(int(x) for x in dims.split('x'))
    matches = [k for k, (w, h, *_) in modes.items() if sorted((w, h)) == size]
    require(len(matches) == 1, 'need exactly one display at the output size')
    display = matches[0]
    rows = samples[display]
    ticks = [v[1] for v in rows]
    require(ticks[0] <= start and ticks[-1] >= end, 'incomplete refresh window')
    count = rows[-1][0] - rows[0][0] + 1
    ns = (ticks[-1] - ticks[0]) / (count - 1)
    require(abs(ns - period) < period * .035, 'refresh cadence and surface disagree')

    timed = set(layer)
    phases = defaultdict(Counter)
    assigned = defaultdict(list)
    for frame in result['frames']:
        for slot in frame['slots']:
            phase = slot['phase']
            phases[phase]['slots'] += 1
            if slot['status'] != 'unique_signal' or slot['signal'] not in timed:
                continue
            phases[phase]['layer'] += 1
            t = slot['signal']
            n = nearest(rows, ticks, t)
            if n is not None:
                phases[phase]['bracketed'] += 1
                assigned[n].append((phase, t - ticks[n], frame))

    offsets = []
    confirmed = {}
    for n, matches in assigned.items():
        if len(matches) != 1:
            for phase, _, _ in matches:
                phases[phase]['collision'] += 1
            continue
        phase, dt, frame = matches[0]
        counters = phases[phase]
        counters['single'] += 1
        offsets.append(dt)
        for us in (0, 100, 250, 500, 1000):
            counters[f'within_{us}us'] += abs(dt) <= us * 1000
        if abs(dt) <= 100_000:
            confirmed[ticks[n] + dt] = rows[n][0]
        if phase == 'real' and abs(dt) <= 100_000 and frame['flags'] & 1:
            counters['opportunities_100us'] += 1
            counters['corrected_100us'] += frame['corrected'] == 1
            counters['corrected_post_100us'] += frame['corrected'] == 1 and bool(frame['flags'] & 128)

    intervals = [b[1] - a[1] for a, b in zip(rows, rows[1:]) if b[0] == a[0] + 1]
    chains = {}
    groups = runs(result['frames'], confirmed, chains)
    return dict(mode=list(modes[display]), hz=round(1.e9 / ns, 4), expected=count,
                observed=len(ticks), missing=count - len(ticks), interval_ms=distribution(intervals),
                query_ms=distribution(end - begin for _, _, begin, end in rows),
                phases={k: dict(v) for k, v in phases.items()}, offset_ms=distribution(offsets),
                runs_100us=groups, chains_100us=chains)
