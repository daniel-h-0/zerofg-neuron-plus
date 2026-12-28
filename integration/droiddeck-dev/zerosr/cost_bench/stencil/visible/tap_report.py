"""Compare each GPU optimization against Whole and the prior color decision against Ahead."""
import argparse
import json
from pathlib import Path
from statistics import median

from edge_report import HERE, analyze, build, require, timing
from tap_probe import ARMS, EXACT, PACKET
from vote_report import cell

PREVIOUS = {
    'edge-results.json': 'e1b2f9c53cacf06eb644410e43e2cbe13b5ef3ce1793c9666b34da8d02e4415f',
    'edge-software.json': 'cb33386a1b307d5f015fca554a8fdb9f3070ab2b4a67776529198f626a86cbd6',
}


def profile(times, labels, factors):
    groups = {'all': list(labels)}
    groups.update({str(n): [i for i in factors if factors[i] == n] for n in (2, 3, 4)})
    for i, key in labels.items():
        groups.setdefault(key, []).append(i)
    results = {}
    for arm, name in enumerate(ARMS[1:], 1):
        summary = {}
        for key, indices in groups.items():
            rounds = [[] for _ in range(4)]
            combined = []
            for i in indices:
                diffs = []
                for r, rows in enumerate(rounds):
                    a, x = times[i, r, 0]
                    b, y = times[i, r, arm]
                    rows.append((x, y, int(b < a)))
                    diffs.append(y - x)
                combined.append(sum(diffs) / len(diffs))
            warm = timing(rounds[1] + rounds[2])
            summary[key] = dict(first=timing(rounds[0])['paired'], warm=warm['paired'],
                                retry=timing(rounds[3])['paired'], averaged=round(median(combined), 6),
                                faster_averaged=sum(v < 0 for v in combined))
            if key == 'all' or key in ('2', '3', '4'):
                summary[key].update(warm=warm, first=timing(rounds[0]), retry=timing(rounds[3]))
        results[name] = summary
    return results


def report(root, host=False):
    filename = 'edge-software.json' if host else 'edge-results.json'
    baseline = HERE / filename
    require(build.digest(baseline) == PREVIOUS[filename], 'earlier reference')
    prior = json.loads(baseline.read_text())
    data = analyze(root, host, packet=PACKET, prefix='tap', names=ARMS, profile=profile)
    result = []
    for row, ref in zip(data, prior, strict=True):
        for key in ('driver', 'height', 'pairs', 'rounds', 'digest_without_timings', 'quality', 'scenes'):
            require(row[key] == ref[key], 'different output or schedule ' + key)
        # The signed previous report has the same per-scene scores.
        del row['scenes']
        result.append(row)
    if host:
        for h, key in ((720, 80), (1080, 67)):
            for mode in ('DIRECT', 'COMPAT', 'PACKED', 'TRANSFER'):
                name = root / f'tap-edge-{h}-GPU_{mode}.csv'
                row = cell(name, 'host', key, 'edge', EXACT, mode in ('PACKED', 'TRANSFER'))
                row.update(mode=mode, width=66 if key == 80 else 97)
                result.append(row)
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('--host', action='store_true')
    args = parser.parse_args()
    print(json.dumps(report(args.root, args.host), indent=2))
