"""Count paired SR calls that could no longer affect a submitted successor."""
import argparse
from hashlib import sha256
import json
from pathlib import Path
from statistics import median

from readback import parse, require


def digest(path):
    return sha256(path.read_bytes()).hexdigest()


def count(sources, deferred, start, end, record):
    def corrected(s):
        hit = s['R'][1]
        return (hit if hit != 2 else deferred.get(s['S'][0])) == 1

    window = {k: s for k, s in sources.items()
              if start <= s['time'] < end and s['S'][5] & 1 and s['R'][0]}
    counts = record['counts']
    require(window and len(window) == counts['opportunities']
            and sum(map(corrected, window.values())) == counts['corrected']
            and sum('H' in s for s in window.values()) == counts['htp_completed'],
            'different source population')
    # Index from the entire trace. The earlier job can precede the window.
    owners = {}
    for k, s in sources.items():
        if 'N' in s and s['N'][0] and 'W' in s:
            ticket = s['N'][0]
            require(ticket not in owners, 'duplicate job ticket')
            owners[ticket] = k
    spent = []
    adjacent = completed = 0
    for k, draw in window.items():
        t = draw['S'][0]
        if not (t and owners.get(t) == k-1 and owners.get(t+1) == k):
            continue
        adjacent += 1
        if 'H' not in draw:
            continue
        completed += 1
        queued = draw['W'][0]
        prior, _, ready, finish, tail, done = sources[k-1]['W']
        if queued >= ready:
            continue
        # The successor queues after a successful claim. The previous
        # fence becomes ready before the SR worker can take its loan.
        require(prior <= queued < ready <= draw['H'][0] <= draw['H'][3] <= finish <= tail <= done,
                'inconsistent successor chronology')
        require(not corrected(draw), 'late work counted as a correction')
        spent.append((ready - queued, finish - ready, tail - finish))

    def ms(value):
        return round(value / 1e6, 5)

    gross = sum(row[1] for row in spent)
    return dict(trace=record['sha256']['trace.csv'], opportunities=len(window), corrected=counts['corrected'],
                completed=counts['htp_completed'], adjacent=adjacent, active_adjacent=completed,
                after_successor=len(spent), already_applied=0,
                successor_lead_median_ms=ms(median(z[0] for z in spent)) if spent else None,
                gross_worker_ms=ms(gross), gross_per_source_ms=ms(gross/len(window)),
                gross_with_tail_ms=ms(sum(z[1] for z in spent if z[2] > 100000)),
                note='A concurrent GPU tail can mask saved worker time. No throughput prediction.')


def audit(directory, row):
    for name in ('start', 'end', 'trace.csv'):
        require(digest(directory/name) == row['sha256'][name], 'different ' + name)
    start, end = (int((directory/key).read_text()) for key in ('start', 'end'))
    require(abs((end-start)/1e9 - row['seconds']) < 1e-6, 'different interval')
    sources, _, deferred = parse((directory/'trace.csv').read_text())
    return count(sources, deferred, start, end, row)


def verify(evidence, root=None):
    receipt = json.loads((evidence/'spent.json').read_text())
    for number, batch in receipt.items():
        name = 'game-pair-' + number + '.json'
        require(batch['evidence'] == name and digest(evidence/name) == batch['sha256'], 'changed build receipt')
        doc = json.loads((evidence/name).read_text())
        require(batch['series'] == doc['series_sha256'], 'different windows')
        windows = {w['name']: w for w in doc['windows']}
        for name, observed in batch['windows'].items():
            row = windows[name]
            require(observed['trace'] == row['sha256']['trace.csv']
                    and observed['opportunities'] == row['counts']['opportunities']
                    and observed['corrected'] == row['counts']['corrected']
                    and observed['completed'] == row['counts']['htp_completed']
                    and 0 <= observed['after_successor'] <= observed['active_adjacent'] <= observed['completed']
                    and observed['active_adjacent'] <= observed['adjacent'] <= observed['opportunities']
                    and observed['already_applied'] == 0, 'changed window ' + name)
            if root is not None:
                require(audit(root / ('panel'+number) / name, row) == observed, 'different trace replay ' + name)
    return receipt


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--traces', type=Path, help='private directory containing panel42 and panel54')
    args = p.parse_args()
    evidence = Path(__file__).resolve().parents[2] / 'measurements/evidence'
    for build, group in verify(evidence, args.traces).items():
        for key, result in group['windows'].items():
            print(build, key, result['after_successor'], 'of', result['completed'])
