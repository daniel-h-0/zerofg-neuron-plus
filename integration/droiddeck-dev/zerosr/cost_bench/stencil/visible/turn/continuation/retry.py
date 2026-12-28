"""Check abort isolation and later interiors on both accepted and unrelated groups."""
import argparse
from contextlib import ExitStack
import hashlib
import json
from pathlib import Path
import sys
import tempfile

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from chronological import build, observations
from turn_score import renderer, require, sha

MODES = ('control', 'retry', 'abandon')


def sequence(program, height):
    lead, middle, end = observations(program, height, (217, 96, 55, 0, 4))
    # The first detector cut and both recovered non-cuts cross a group
    # boundary. Follow them with a genuine edit and an unrelated hold.
    for name, item in zip(('lead', 'continued', 'continued_again'), (lead, middle, end), strict=True):
        yield name, item[0], item[1], name == 'lead', 3
    scene = tuple(observations(program, height, (77, -113, 109, 2, 3)))
    yield 'unrelated', end[1], scene[0][0], False, 3
    yield 'held', scene[0][0], scene[0][0], False, 2
    yield 'changed_rate', scene[0][0], scene[0][1], False, 1
    yield 'following', scene[1][0], scene[1][1], False, 3
    yield 'restart', lead[0], lead[1], True, 3


def compare(study, control, candidate, folder):
    results = []
    for h in (720, 1080):
        program = build(study, h, folder)
        with ExitStack() as stack:
            def start(tree, mode):
                return stack.enter_context(renderer(tree / f'replay/fg-{h}', mode, MODES))
            reference = start(control, 'control')
            variants = {mode: start(candidate, mode) for mode in MODES}
            rows = []
            for name, a, b, reset, count in sequence(program, h):
                request = a, b, reset, count
                frame = reference(*request)
                if name == 'held':
                    require(all(np.array_equal(f, a) for f in frame), 'held source')
                for mode, replay in variants.items():
                    require(np.array_equal(replay(*request), frame), f'{h} {mode} {name}')
                rows.append(dict(name=name, phases=count, reset=reset, a=sha(a), b=sha(b), output=sha(frame)))
                print(h, name, count, file=sys.stderr, flush=True)
            require(rows[0]['output'] == rows[-1]['output'], 'reset drift')
            digest = hashlib.sha256(json.dumps(rows, sort_keys=True, separators=(',', ':')).encode()).hexdigest()
            results.append(dict(height=h, groups=len(rows), phases=sum(r['phases'] for r in rows),
                                modes=MODES, sha256=digest, initial=[r['output'] for r in rows[:3]]))
    return results


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('study', 'control', 'candidate'):
        parser.add_argument(name, type=lambda x: Path(x).resolve())
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        print(json.dumps(compare(**vars(args), folder=Path(tmp)), indent=2))
