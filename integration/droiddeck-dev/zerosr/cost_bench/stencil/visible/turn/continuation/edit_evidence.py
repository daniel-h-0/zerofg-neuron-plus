"""Disjoint recording splices with persistent screen content and challenging negative controls."""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import sys
import tempfile

import numpy as np

from telemetry import CANDIDATE, renderer, require, sha, signed
import cases

CHALLENGE = 'edea899d6ee47b07ad7978e528e7240c695f4428c53e5b3064134049b8d93d7a'


def histories(captures, evaluation, targets=False):
    # Each of the two recording families is disjoint in clip identity.
    # Calibration uses the eight numbered game captures. Evaluation retains
    # all twelve sky/ace sequences. No Station data participates.
    clips = {}
    for name, index, _, a, b, truth, _ in cases.recordings(captures):
        if name.endswith('_r1') == evaluation or len(truth) != 1:
            continue
        frames = clips.setdefault(name, {})
        frames[index], frames[index+1], frames[index+2] = a, truth[0], b
    require(len(clips) == (12 if evaluation else 8), 'missing recording')
    names = sorted(clips)
    for index, name in enumerate(names):
        for skip in (1, len(names)//2):
            right = names[(index + skip) % len(names)]
            for gap in (2, 3, 4):
                left = clips[name]
                start = len(left)//2 - gap
                after = clips[right]
                end = len(after)//2
                for mask in (False, True):
                    images = [left[start], left[start+gap], after[end], after[end+gap]]
                    if mask:
                        fixed = images[0]
                        images = [p.copy() for p in images]
                        for p in images:
                            # Preserve a fixed 1/8-width display ribbon along each
                            # side. This can produce strong co-located correlation
                            # even if the active picture changes altogether.
                            p[:, :160] = fixed[:, :160]
                            p[:, -160:] = fixed[:, -160:]
                    if targets:
                        early = [after[end-gap+p] for p in range(1, gap)]
                        late = [left[start+gap+p] for p in range(1, gap)]
                        if mask:
                            early = [p.copy() for p in early]
                            late = [p.copy() for p in late]
                            for p in (*early, *late):
                                p[:, :160], p[:, -160:] = fixed[:, :160], fixed[:, -160:]
                        yield images[:3], dict(early=early, late=late)
                        continue
                    for slot, (a, b) in enumerate(zip(images, images[1:])):
                        meta = dict(left=name, right=right, skip=skip, gap=gap, mask=mask, slot=slot)
                        yield meta, a, b


def challenge(study, height, tmp, targets=False):
    source = study / 'turns/challenge.py'
    signed(source, CHALLENGE)
    fixture = cases.fixture(study)
    sys.path.insert(0, str(source.parent))
    spec = importlib.util.spec_from_file_location('_challenge', source)
    probe = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(probe)
    shape = height, height*16//9, 4
    program = fixture.build(height, tmp)
    schedule = probe.layout()
    records = []
    for row in schedule:
        record, a, b, truth = probe.render(program, height, row)
        records.append(record)
        def array(f):
            return np.frombuffer(f, 'u1').reshape(shape)
        frame = row, array(a), array(b)
        yield (*frame, [array(t) for t in truth]) if targets else frame
    require(probe.digest(records) == probe.PACKETS[height], 'holdout packets')


def measure(folder, height, rows):
    count = 0
    with renderer(folder / f'replay/fg-{height}', 'control', CANDIDATE) as generate:
        for row, a, b in rows:
            frames = generate(a, b, row.get('slot', 0) == 0, row['gap']-1)
            endpoints = hashlib.sha256(a.tobytes() + b.tobytes()).hexdigest()
            print(json.dumps(dict(**row, endpoints=endpoints, output=sha(frames))), flush=True)
            count += 1
    return count


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('tree', type=Path)
    parser.add_argument('source', type=Path)
    parser.add_argument('mode', choices=('development', 'evaluation', 'challenge'))
    parser.add_argument('--height', type=int, choices=(720, 1080), default=720)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        if args.mode == 'challenge':
            stream = challenge(args.source, args.height, Path(tmp))
            total = 96
        else:
            require(args.height == 720, 'recording dimensions')
            stream = histories(args.source, args.mode == 'evaluation')
            total = 432 if args.mode == 'evaluation' else 288
        require(measure(args.tree, args.height, stream) == total, 'unexpected evidence count')
