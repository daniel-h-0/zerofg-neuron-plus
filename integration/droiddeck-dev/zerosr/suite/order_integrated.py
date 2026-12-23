"""Score a steady t82 Lite + Neuron+ x3 window, including gaps before entry."""
import argparse
import json
from pathlib import Path

from order_linear import analyze, read, require, stats


def score(text, mode, variant=0, duration=30):
    require(mode in ('off', 'fixed', 'adaptive'), 'unknown pacing mode')
    require(0 <= variant <= 8 and (not variant or mode == 'adaptive'), 'invalid variant')
    require(duration >= 1, 'invalid duration')
    require('AUTO-SKIP' not in text and 'FAILED' not in text, 'skipped or failed')
    text = "\n" + text + "\n"
    if '\nMEASURED\n' in text or '\nFINISHED' in text:
        require(text.count('\nMEASURED\n') == text.count('\nFINISHED') == 1, 'partial or mixed runs')
        text = text.split('\nMEASURED\n')[1]
        require('\nFINISHED' in text, 'reversed markers')
        text = text.split('\nFINISHED')[0]
    lines = text.splitlines()
    rows = read(lines, duration)
    result = analyze(rows, 3, False)
    require(not result['gaps'] and not result['missing_slots'] and
            result['requested'] == result['made'], 'incomplete series')
    receipts = {}
    for line in lines:
        if 'V82 ' not in line:
            continue
        serial, setting, armed, period = map(int, line.split('V82 ', 1)[1].split())
        require(serial not in receipts, 'duplicate V82')
        receipts[serial] = setting, armed, period

    armed_count = hits = offers = extra = 0
    for row in rows:
        serial, locked = row[0], row[17]
        require(serial in receipts, 'missing V82')
        setting, armed, period = receipts[serial]
        require(setting == variant, 'changed variant')
        require(0 <= armed <= locked and (mode == 'adaptive' or not armed), 'unexpected feedback')
        require(period in (0, 16667) or (armed and 25000 <= period <= 26250), 'invalid period')
        require(mode != 'off' or period == 0, 'unexpected receipt')
        armed_count += armed
        hits += period > 0
        offers += period > 25000
        extra += max(0, period - 25000)
    if mode == 'fixed':
        require(hits > .85 * len(rows), 'insufficient fixed receipts')
    if mode == 'adaptive':
        require(sum(receipts[r[0]][2] >= 25000 for r in rows) > .85 * len(rows),
                'insufficient adaptive receipts')

    ingress = [r[1] - p[1] for p, r in zip(rows, rows[1:])]
    output = [r[5] - p[5] for p, r in zip(rows, rows[1:])]
    result.update(armed=armed_count, receipts=hits, extended=offers, avg_extra=extra / len(rows),
                  ingress=stats(ingress), entry_to_submit=stats([r[5] - r[1] for r in rows]),
                  ingress_gaps=sum(d > 33333 for d in ingress),
                  submit_gaps=sum(d > 33333 for d in output),
                  both_gaps=sum(min(i, o) > 33333 for i, o in zip(ingress, output)))
    return result


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('path', type=Path)
    p.add_argument('mode', choices=['off', 'fixed', 'adaptive'])
    p.add_argument('--variant', type=int, default=0)
    p.add_argument('--seconds', type=int, default=30)
    args = p.parse_args()
    print(json.dumps(score(args.path.read_text(), args.mode, args.variant, args.seconds)))
