"""Require byte-exact retention on signed recordings, reconstructed inputs and policy controls."""
import argparse
from contextlib import ExitStack
import hashlib
import json
from pathlib import Path
import sys
import tempfile

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import cases
from chain import inputs, samples, verify
from probe import CANDIDATE, REFERENCE
from rim_replay import recordings, renderer, require, sha

# SHA-256 of the ordered raw digests of all Joined interior images.
# The same stream paired with the Detail outputs is signed in seam.py.
RAW = 'bebcaf60f5758084dc9abf0f01b2c5fefbe40544eeb3b94021f49f1eb02a0c0d'


def raw(candidate, captures):
    digest, count = hashlib.sha256(), 0
    with renderer(candidate / 'replay/fg-720', 'control', CANDIDATE) as run:
        for _, _, reset, a, b, truth, _ in recordings(captures):
            for frame in run(a, b, reset, len(truth)):
                digest.update(hashlib.sha256(frame).digest())
                count += 1
    require(count == 1786 and digest.hexdigest() == RAW, 'changed recorded output')
    return dict(frames=count, sha256=digest.hexdigest())


def reconstructed(candidate, source, retained, joint, results):
    digest, count = hashlib.sha256(), 0
    for mode in ('pre', 'post'):
        for h in (720, 1080):
            pins = json.loads((results / f'{mode}-{h}.json').read_text())
            verify(pins, inputs()[str(h)][mode])
            with renderer(candidate / f'replay/fg-{h}', 'control', CANDIDATE) as run:
                for row, data in zip(pins, samples(source, retained, joint, h, mode), strict=True):
                    clip, start, reset, a, b, ga, gm, gb, labels = data
                    require((row['clip'], row['start']) == (clip, start), 'input sequence')
                    for k, item in dict(left=a, right=b, source_a=ga, source_b=gb,
                                        truth=gm, labels=labels).items():
                        require(row[k] == sha(item), 'changed ' + k)
                    x = run(a, b, reset, 1)[0]
                    require(sha(x) == row['baseline'], 'changed chain output')
                    digest.update(hashlib.sha256(x).digest())
                    count += 1
    require(count == 172, 'incomplete chain')
    return dict(frames=count, sha256=digest.hexdigest())


def batch(candidate, reference, study, height, folder):
    picks = {(187, 'yaw'), (192, 'yaw'), (202, 'combined'), (207, 'roll'),
             (197, 'still'), (187, 'edit'), (182, 'mirror_edit')}
    turns = cases.fixture(study)
    scene = turns.build(height, folder)
    chosen = [case for case in cases.axes(scene, height, False)
              if (case[0]['seed'], case[0]['group']) in picks]
    require(len(chosen) == len(picks), 'incomplete policy matrix')
    with ExitStack() as stack:
        # Each process is blocked reading its pipe except the one being measured.
        ref = stack.enter_context(renderer(reference / f'replay/fg-{height}', 'mark', REFERENCE))
        trial = candidate / f'replay/fg-{height}'
        calls = {k: stack.enter_context(renderer(trial, k, CANDIDATE)) for k in CANDIDATE}
        for row, a, b, t in chosen:
            gap = len(t) + 1
            diagnostic = ref(a, b, True, len(t)).copy()
            cut = diagnostic[0, 0, 0, 3] == 0
            require((diagnostic[..., 3] == (0 if cut else 255)).all(), 'ambiguous marker')
            diagnostic[..., 3] = 255
            out = {k: call(a, b, True, len(t)) for k, call in calls.items()}
            names = {k: sha(v) for k, v in out.items()}
            require(names['failure'] == sha(diagnostic), 'partial pipeline creation')
            require(names['retry'] == names['control'], 'abandoned recording')
            require(all(np.array_equal(f, a) for f in out['declared']), 'declared cut')
            if cut:
                require(all(np.array_equal(f, a if i * 2 <= gap else b)
                            for i, f in enumerate(out['nearest'], 1)), 'nearest cut')
            else:
                require(names['nearest'] == names['control'] == names['failure'], 'ordinary pair')
            deltas = {}
            for name, base in (('transfer', 'control'), ('packed', 'control'),
                               ('failpacked', 'failure'), ('failtransfer', 'failure')):
                deltas[name] = int(np.max(np.abs(out[name].astype(np.int16) - out[base])))
            require(max(deltas.values()) <= 1, 'path drift')
            changed = names['control'] != names['failure']
            if not changed:
                require(names['packed'] == names['failpacked'] and
                        names['transfer'] == names['failtransfer'], 'changed non-selected path')
            yield dict(row, height=height, gap=gap, changed=changed, deltas=deltas, hashes=names)


def policies(candidate, reference, study):
    rows = []
    for h in (720, 1080):
        with tempfile.TemporaryDirectory() as folder:
            rows.extend(batch(candidate, reference, study, h, Path(folder)))
    changed = sum(r['changed'] for r in rows)
    require(0 < changed < len(rows), 'missing positive or negative control')
    digest = hashlib.sha256(json.dumps(rows, sort_keys=True, separators=(',', ':')).encode()).hexdigest()
    return dict(pairs=len(rows), changed=changed, sha256=digest,
                differences=[[r['height'], r['group'], r['seed'], r['changed'], r['deltas']]
                             for r in rows if max(r['deltas'].values())])


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('candidate', type=Path)
    checks = parser.add_mutually_exclusive_group(required=True)
    checks.add_argument('--recordings', type=Path)
    checks.add_argument('--chain', nargs=4, metavar=('PACE', 'LAYERS', 'JOINT', 'RESULTS'), type=Path)
    checks.add_argument('--policies', nargs=2, metavar=('REFERENCE', 'STUDY'), type=Path)
    args = parser.parse_args()
    if args.recordings:
        result = raw(args.candidate, args.recordings)
    elif args.chain:
        result = reconstructed(args.candidate, *args.chain)
    else:
        result = policies(args.candidate, *args.policies)
    print(json.dumps(result, indent=2))
