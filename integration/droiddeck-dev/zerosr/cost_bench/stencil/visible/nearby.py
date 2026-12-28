"""Evaluate spatial guards after the exact Detail and unmodified GPU pictures are decoded."""
import argparse
import json
from pathlib import Path
import sys

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import seam
import seam_chain

NAMES = ('hard', 'descent', 'bounded', 'closed', 'pin', 'all_neighbors', 'solid',
         'spread', 'interior', 'guarded', 'together', 'quiet', 'border')


def variants(base, trial, links):
    """Use only the two rendered pictures. Links include repeated display-edge coordinates."""
    changed = (base != trial).any(1)
    before, after = base[links], trial[links]
    # Three versions of the same four incident RGB contrasts.
    original = np.abs(base[:, None, :] - before).sum(-1)
    alone = np.abs(trial[:, None, :] - before).sum(-1)
    group = np.abs(trial[:, None, :] - after).sum(-1)
    low = np.minimum(base, before.min(axis=1))
    high = np.maximum(base, before.max(axis=1))

    def keep(active):
        return np.where(active[:, None], trial, base)

    mask = changed[links]
    descent = alone.sum(1) < original.sum(1)
    coherent = group.sum(1) <= original.sum(1)
    no_cross = ((alone <= original) | mask).all(1)
    supported = mask.sum(1) >= 3
    return dict(hard=trial,
                descent=keep(descent),
                bounded=np.clip(trial, low, high),
                closed=keep(descent & coherent),
                pin=keep((alone <= original).all(1) & descent),
                all_neighbors=keep(no_cross),
                solid=keep(no_cross & supported & coherent),
                spread=keep(supported & coherent),
                interior=keep(mask.all(1)),
                guarded=keep(mask.all(1) & coherent),
                together=keep((group <= original).all(1)),
                quiet=keep((group <= original).all(1) & supported),
                border=keep((~mask).any(1) & descent & no_cross))


def compare(index, data, shape=seam.SHAPE, left=0, right=0):
    before, after, truth = data.astype(np.int16)
    near = seam.neighbors(index, shape)
    phases = [variants(a, b, near) for a, b in zip(before, after, strict=True)]
    # Recompute the actual change mask and all incident edges after
    # each veto. A modified mask can create a new crossing inside the
    # original patch. Keep unchanged phases for the temporal residual.
    for name in NAMES:
        corrected = np.stack([p[name] for p in phases])
        packed = np.stack((before, corrected, truth))
        for row in seam.compare(index, packed, shape, left, right, blends=lambda *_: {'hard': 8}):
            yield dict(row, method=name)


def validate(measured, raw):
    here = Path(__file__).resolve().parent
    earlier = json.loads((here / ('seam-results.json' if raw else 'seam-chain.json')).read_text())
    for key in ((None,) if raw else ('pre', 'post')):
        before = earlier if key is None else earlier[key]
        now = measured if key is None else measured[key]
        seam.require(before['frames'] == now['frames'] and
                     before['methods']['hard'] == now['methods']['hard'], 'changed Detail control')
        seam.require(tuple(now['methods']) == NAMES, 'missing guard')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    kind = parser.add_mutually_exclusive_group(required=True)
    kind.add_argument('--recordings', type=Path)
    kind.add_argument('--chain', nargs=4, metavar=('PACE', 'LAYERS', 'JOINT', 'RESULTS'), type=Path)
    args = parser.parse_args()
    if args.recordings:
        engine = args.build / 'replay/fg-720'
        result = seam.summary(seam.replay(engine, args.recordings, evaluate=compare), NAMES)
    else:
        result = seam_chain.score(args.build, *args.chain, evaluate=compare, names=NAMES)
    validate(result, args.recordings is not None)
    print(json.dumps(result, indent=2))
