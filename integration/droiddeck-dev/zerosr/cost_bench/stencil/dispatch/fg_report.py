"""Check independent ZeroFG cache files, startup, driver switches and unchanged firmware controls."""
import argparse
import csv
import json
from pathlib import Path
import re

import policy_report
from cache_report import DRIVERS, digest, require

CENTER = '8d64726f014660367f11122ce0e749d36f47c71b01bf4d7446f61130000dcf69'
MANIFEST = 'eb4bb3085ca0d0a241201b45054495d2ca288785866377ea5509be566d7960d6'


def files(line, state, driver, mode):
    readout = re.fullmatch(r'saved=(\d+) ns=(\d+) prior=(\d+) digest=(\d+) peer=(\d+) peer_digest=(\d+) turnip=(\d+)',
                           line)
    require(readout, 'file readout')
    saved, ns, prior, after, peer, fingerprint, turnip = map(int, readout.groups())
    require(turnip == int(driver == 'turnip'), 'wrong cache folder')
    other = 'system' if turnip else 'turnip'
    require((peer, fingerprint) == state.get(other, (0, 0)), 'changed sibling')
    previous = state.get(driver, (0, 0))
    require((previous == (0, 0)) == (mode == 1) and prior == previous[1], 'missing or changed own cache')
    require(0 < after < 2**64 and saved >= 56 and ns > 0, 'invalid save')
    if mode == 0:
        require((saved, after) == previous, 'disabled cache changed')
    state[driver] = (saved, after)
    return saved, ns, peer


def analyze(root, host=False, whole=False):
    if not host:
        manifest = root / 'SHA256SUMS'
        require(digest(manifest) == (CENTER if whole else MANIFEST), 'packet identity')
        hashes = dict(line.split()[::-1] for line in manifest.read_text().splitlines())
        path = Path(__file__).with_name('policy-results.json')
        require(digest(path) == 'b029e9351a6144522d9a0de39af4612e0e76da474f400c9ccc77849be3f7083c',
                'legacy receipt')
        expected = {(r['driver'], r['height']): r['fingerprints'] for r in json.loads(path.read_text())}
    result, pids = [], set()
    for height in (720, 1080):
        order = ('system', 'turnip') if height == 720 else ('turnip', 'system')
        samples = {d: [] for d in order}
        signatures = {d: [] for d in order}
        siblings = {d: [] for d in order}
        shared = {}
        for i in ([1, 2, 0] if host else range(-1, 9)):
            mode = i if host else policy_report.order(i)
            # Independent trial directories for every deliberate cold seed.
            state = {} if not host and i >= 0 and mode == 1 else shared
            for driver in order:
                path = root / f'{driver}-{height}-{i}.csv'
                if not host:
                    meta = json.loads(path.with_suffix('.json').read_text())
                    require(meta['app'] == hashes[f'fg-{height}'] and meta['driver'] == driver and
                            meta['result'] == 0, 'target executable')
                err = path.with_suffix('.err')
                lines = err.read_text().splitlines()
                target = 'host' if host else driver
                require(len(lines) == 2 and lines[0].startswith(f'driver={DRIVERS[target][0]} '), 'diagnostics')
                saved, ns, peer = files(lines[1], state, driver, mode)
                with path.open() as stream:
                    rows = list(csv.DictReader(stream))
                require(rows and rows[0]['pid'] not in pids, 'process reuse')
                pids.add(rows[0]['pid'])
                samples[driver].append((rows, saved, ns))
                siblings[driver].append(peer)
                signatures[driver].append([digest(path), digest(err)])
        for driver in order:
            row = policy_report.score(samples[driver], 'host' if host else driver, height)
            if not host:
                require(row['fingerprints'] == expected[driver, height], 'legacy pixels')
            row.update(folder=driver, peer_bytes=siblings[driver], sha256=signatures[driver])
            result.append(row)
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('--host', action='store_true')
    parser.add_argument('--whole', action='store_true')
    args = parser.parse_args()
    print(json.dumps(analyze(args.root, args.host, args.whole), indent=2))
