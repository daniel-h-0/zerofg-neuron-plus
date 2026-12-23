"""Validate and summarize a steady O78 group trace. All recorded times are us."""
import argparse
import json
from math import ceil
from pathlib import Path
import statistics


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def read(lines, duration):
    rows = []
    for line in lines:
        if 'O78 ' not in line:
            continue
        row = tuple(map(int, line.split('O78 ', 1)[1].split()))
        require(len(row) == 25, 'partial O78 group')
        if rows and row[5] - rows[0][5] >= duration * 1e6:
            break
        rows.append(row)
    require(len(rows) >= 2 and rows[-1][5] - rows[0][5] >= (duration - .2) * 1e6,
            'short trace')
    return rows


def stats(values):
    v = sorted(values)
    return [round(x / 1000, 3) for x in
            (statistics.median(v), v[ceil(.95 * len(v)) - 1], max(v))]


def analyze(rows, mult, linear):
    elapsed, stages, intervals, backlog = [], [], [], []
    start = rows[0][5]
    prev = None
    oldest = 0
    for index, row in enumerate(rows):
        (serial, s, take, signal, seen, sent, dsp, want, made, shown, cut,
         iw, ih, ow, oh, grid, temporal, lock, post, queued, ready, done,
         copy, request, selected) = row
        require((iw, ih, ow, oh, grid, temporal, post, want) ==
                (1920, 1080, 1920, 1080, 1, 1, 0, mult - 1), 'route changed')
        require(request == linear and selected == (made if linear else 0),
                'transfer route inactive or changed')
        require(0 <= shown <= shown + cut <= made <= want and lock in (0, 1),
                'inconsistent outcome')
        require(s <= queued <= ready <= done <= take <= copy <= signal <= seen <= sent,
                'clock sequence')
        if prev:
            require(serial > prev[0] and s > prev[1] and sent > prev[5], 'group order')
            intervals.append(sent - prev[5])
        while oldest < index and rows[oldest][5] <= s:
            oldest += 1
        backlog.append(index - oldest)
        stages.append((queued-s, ready-queued, done-ready, dsp, take-done,
                       copy-take, signal-copy, seen-signal, sent-seen))
        elapsed.append(signal - s)
        prev = row
    require(sum(r[17] for r in rows) > .6 * len(rows), 'insufficient temporal lock')
    require(sum(r[8] for r in rows) > 0, 'no generated frames')
    names = 'input_record input_wait worker dsp dequeue output_record output_wait observe submit'
    parts = list(zip(*stages))
    slow = [r for r, value in zip(stages, elapsed) if value > 60000]
    return dict(groups=len(rows), groups_s=round((len(rows)-1)*1e6/(prev[5]-start), 2),
                gaps=prev[0]-rows[0][0]+1-len(rows), lock=sum(r[17] for r in rows),
                requested=sum(r[7] for r in rows), made=sum(r[8] for r in rows),
                shown=sum(r[9] for r in rows), cuts=sum(r[10] for r in rows),
                missing_slots=sum(r[8]-r[9]-r[10] for r in rows),
                older_at_ingress=[backlog.count(i) for i in range(max(backlog)+1)],
                fence=stats(elapsed), interval=stats(intervals), over60=len(slow),
                stages=dict(zip(names.split(), map(stats, parts))),
                over60_stages=dict(zip(names.split(), map(stats, zip(*slow)))))


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('path', type=Path)
    p.add_argument('mult', type=int, choices=(2, 3, 4))
    p.add_argument('--linear', action='store_true')
    p.add_argument('--seconds', type=int, default=30)
    args = p.parse_args()
    text = args.path.read_text()
    if '\nMEASURED\n' in text:
        require('FINISHED' in text and 'FAILED' not in text and 'AUTO-SKIP' not in text,
                'incomplete measurement')
        text = text.split('\nMEASURED\n', 1)[1].split('\nFINISHED')[0]
    print(json.dumps(analyze(read(text.splitlines(), args.seconds), args.mult, args.linear)))


if __name__ == '__main__':
    main()
