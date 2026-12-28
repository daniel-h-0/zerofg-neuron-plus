"""Locate paired knot misses relative to the compositor's decision interval."""
import argparse
from collections import Counter, defaultdict
import json
from pathlib import Path

from readback import millis, parse, require
from spent import digest


def paired(row):
    cfg = row['requested']
    return (cfg.get('generation') == 'neuron' and cfg.get('grid') == 'npu'
            and cfg['continuous'] and cfg['schedule'] in ('normal', 'early'))


def count(sources, start, end, row):
    window = {k: v for k, v in sources.items() if start <= v['time'] < end
              and v['S'][5] & 1 and v['R'][0]}
    counters = row['counts']
    require(paired(row) and window and len(window) == counters['opportunities']
            and all(v['R'][0] == 5 and v['R'][1] in (0, 1) for v in window.values())
            and sum(v['R'][1] for v in window.values()) == counters.get('corrected', 0)
            and sum('H' in v for v in window.values()) == counters.get('htp_completed', 0),
            'wrong route or source population')
    totals, times = Counter(), defaultdict(list)
    for k, v in window.items():
        t, _, _, sample, _, _ = v['S']
        prev, succ = sources.get(k-1), sources.get(k+1)
        # On startup and after discontinuities a source can appear twice.
        # parse attaches asynchronous events to the first matching draw.
        hit = v['R'][1]
        if not (t > 1 and prev and succ and prev['S'][0] == t-1 and succ['S'][0] == t+1
                and prev['S'][5] & succ['S'][5] & 1
                and 'W' in prev and 'W' in v and prev.get('N', [0])[0] == t
                and v.get('N', [0])[0] == t+1
                and prev['R'][0] == succ['R'][0] == 5):
            totals['outside_hit' if hit else 'outside_miss'] += 1
            continue
        # jsr_npu_step timestamps the incoming source before selecting the
        # prior draw. S is emitted only after resolve. The following draw
        # carries the incoming timestamp through its one-source delay.
        before, after = succ['S'][3], v['time']
        queued, work, ready, returned, _, done = prev['W']
        require(0 < sample <= prev['time'] <= queued <= work <= ready <= returned <= done
                and sample <= before <= after <= v['W'][0], 'inconsistent worker or draw')
        stages = [('queue', work), ('fence', ready)]
        h = v.get('H')
        if h:
            accepted, requesting, acquired, reply, written, _ = h
            require(ready <= accepted <= requesting <= acquired <= reply <= written
                    and reply <= returned, 'inconsistent SR clock')
            stages += list(zip(('dispatch', 'prepare', 'lease', 'execute', 'publish'), h[:5]))
        times['selection_bound'].append(after - before)
        times['record_to_queue'].append(queued - sample)
        times['queue_to_work'].append(work - queued)
        times['work_to_fence_return'].append(ready - work)
        if hit:
            require(h and written <= after, 'correction precedes publication')
            totals['hit'] += 1
            if written <= before:
                times['known_lead'].append(before - written)
            continue
        for name, stamp in stages:
            if stamp > after:
                totals[name] += 1
                times['known_lag'].append(stamp - after)
                break
        else:
            totals['no_reply' if not h else 'overlap' if written >= before else 'early_reply'] += 1
    require(sum(totals.values()) == len(window), 'lost observations')
    return dict(trace=row['sha256']['trace.csv'], opportunities=len(window),
                counts=dict(totals), ms={k: millis(v) for k, v in times.items()})


def audit(directory, row):
    for name in ('start', 'end', 'trace.csv'):
        require(digest(directory/name) == row['sha256'][name], 'different ' + name)
    start, end = (int((directory/key).read_text()) for key in ('start', 'end'))
    require(abs((end-start)/1e9 - row['seconds']) < 1e-6, 'different interval')
    sources, _, _ = parse((directory/'trace.csv').read_text())
    return count(sources, start, end, row)


def report(receipt, traces):
    rows = json.loads(receipt.read_text())['windows']
    require(len({r['name'] for r in rows}) == len(rows) and any(map(paired, rows)),
            'missing or duplicate windows')
    return dict(receipt=digest(receipt), windows={r['name']: audit(traces/r['name'], r)
                                                  for r in rows if paired(r)})


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('receipt', type=Path)
    p.add_argument('traces', type=Path)
    args = p.parse_args()
    print(json.dumps(report(args.receipt, args.traces), indent=2, sort_keys=True))
