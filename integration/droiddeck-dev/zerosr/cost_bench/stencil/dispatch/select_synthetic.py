"""Choose each independent change on four synthetic device cells only."""
import argparse
import hashlib
import json
from pathlib import Path
from statistics import mean


def select(cells, names):
    ids = {(driver, h) for driver in ('system', 'turnip') for h in (720, 1080)}
    if len(cells) != 4 or {(r['driver'], r['height']) for r in cells} != ids:
        raise ValueError('need both drivers and both output heights')
    if not all(r['kind'] == 'synthetic' and r['rounds'] == 4 and r['phases'] == 105 for r in cells):
        raise ValueError('only the constructed search packet is eligible')
    scores = {}
    for name in names:
        groups = [c[name] for c in cells]
        warm = [group['all'] for group in groups]
        costs = [r[key] for r in warm for key in ('paired', 'four_round_paired')]
        splits = {key: mean(r[key] for r in warm)
                  for key in ('ordinary_first', 'trial_first', 'first', 'retry')}
        for factor in ('2', '3', '4'):
            splits[factor] = mean(group[factor]['paired'] for group in groups)
        scores[name] = dict(worst=max(costs), mean=round(mean(costs), 9),
                            splits={k: round(v, 9) for k, v in splits.items()},
                            eligible=max(costs) < 0 and max(splits.values()) < 0)
    winner = min((k for k in scores if scores[k]['eligible']), key=lambda k: scores[k]['mean'], default=None)
    return dict(pick=winner, scores=scores)


def report(strike, gather):
    results = {}
    for label, path, variants in (('search', strike, ('ring', 'first', 'both')),
                                  ('blend', gather, ('late', 'tile', 'pair'))):
        data = path.read_bytes()
        results[label] = dict(sha256=hashlib.sha256(data).hexdigest(), **select(json.loads(data), variants))
    return results


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('strike', type=Path)
    parser.add_argument('gather', type=Path)
    args = parser.parse_args()
    print(json.dumps(report(args.strike, args.gather), indent=2))
