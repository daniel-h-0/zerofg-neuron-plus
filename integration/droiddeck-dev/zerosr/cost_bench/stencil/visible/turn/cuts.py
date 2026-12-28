"""Adversarial untagged edits, full-frame strobes and camera-like jump cuts."""
import argparse
from contextlib import ExitStack
import hashlib
import json
from pathlib import Path
import tempfile

import numpy as np

import cases
from turn_score import CANDIDATE, REFERENCE, control_score, metrics, renderer, require, sha


def flash(frame, white):
    out = np.empty_like(frame)
    out[..., :3] = 255 if white else 0
    out[..., 3] = 255
    return out


def recordings(root):
    clips = {}
    for name, _, _, a, b, t, _ in cases.recordings(root):
        if len(t) != 1:
            continue
        if name not in clips:
            clips[name] = [a, b, b]
        clips[name][-1] = b
    require(len(clips) == 20, 'recording coverage')
    for index, (a, b, c) in enumerate(clips.values()):
        white, black = flash(c, True), flash(c, False)
        # The jump stays inside the same recording to keep the scene similar.
        chain = [('lead', a, b), ('same_recording', b, c), ('white', c, white),
                 ('return_white', white, c), ('black', c, black), ('return_black', black, c)]
        for tag, left, right in chain:
            yield index, tag, tag == 'lead', left, right, 2


def swap(frame, divisor):
    # A hard change to a central panel occupying ~1/4 or 1/16 of the frame.
    h, w = frame.shape[:2]
    a, b = h//(2*divisor), w//(2*divisor)
    edited = frame.copy()
    area = edited[h//2-a:h//2+a, w//2-b:w//2+b, :3]
    area[:] = 255 - area[:, ::-1]
    return edited


def similar(study, h, folder):
    program = cases.fixture(study).build(h, folder)
    for meta, a, b, truth in cases.axes(program, h, True):
        if meta['group'] != 'combined' or meta['seed'] not in (217, 222, 227, 242):
            continue
        gap = len(truth)+1
        # For these edits assume a cut directly to B. No renderer receives
        # that label. The final case is indistinguishable from smooth motion.
        for tag, endpoint in [('large_swap', swap(b, 2)), ('small_swap', swap(b, 4)), ('jump', b)]:
            yield meta['seed'], tag, True, a, endpoint, gap
        yield meta['seed'], 'warm', True, a, b, gap
        white, black = flash(b, True), flash(b, False)
        for tag, left, right in [('flash', b, white), ('recover', white, b),
                                 ('dark', b, black), ('restore', black, b)]:
            yield meta['seed'], tag, False, left, right, gap


def measure(study, captures, reference, candidate, extension, folder):
    score = control_score.scorer(folder)
    for h in (720, 1080):
        with ExitStack() as stack:
            def stream(tree, arm, classes):
                return stack.enter_context(renderer(tree / f'replay/fg-{h}', arm, classes))
            base = stream(reference, 'control', REFERENCE)
            arc = stream(candidate, 'control', CANDIDATE)
            extra = stream(extension, 'control', CANDIDATE) if extension else None
            forced = stream(candidate, 'declared', CANDIDATE)
            source = [similar(study, h, folder)]
            if h == 720:
                source.append(recordings(captures))
            for schedule in source:
                for index, tag, reset, a, b, gap in schedule:
                    req = a, b, reset, gap-1
                    x = base(*req)
                    y = arc(*req)
                    z = extra(*req) if extra else y
                    # A declared boundary selects A until the real B is shown.
                    # Never infer support from only one phase of a group.
                    if tag != 'lead':
                        require(all(np.array_equal(f, a) for f in forced(a, b, True, gap-1)), 'declared edit')
                    if tag in ('lead', 'warm'):
                        continue
                    changed = not np.array_equal(x, y)
                    added = not np.array_equal(y, z)
                    case = dict(height=h, key=index, tag=tag, gap=gap, a=sha(a), b=sha(b),
                                before=sha(x), arc=sha(y), different=not np.array_equal(a, b),
                                changed=changed, phases=gap-1, held=all(np.array_equal(f, b) for f in x))
                    if extension:
                        case.update(added=added, extension=sha(z))
                    if changed or added:
                        truth = np.stack([b]*(gap-1))
                        def error(frames):
                            grades = metrics(score, a, b, truth, frames)
                            return {k: sum(q[k] for q in grades) for k in ('rgb', 'severe')}
                        case['error'] = dict(control=error(x), trial=error(y))
                        if extension:
                            case['error']['extension'] = error(z)
                    yield case


def summarize(rows):
    require(len(rows) == 156, 'incomplete edits')
    result = {}
    for tag in sorted({r['tag'] for r in rows}):
        q = [r for r in rows if r['tag'] == tag]
        summary = dict(pairs=len(q), phases=sum(r['phases'] for r in q))
        for key in ('different', 'changed', 'held', 'added'):
            if key in q[0]:
                summary[key] = sum(r[key] for r in q)
        changed = [r for r in q if 'error' in r]
        if changed:
            summary['changes'] = [[r['height'], r['key']] for r in changed]
            pixels = sum(r['phases']*r['height']**2*16//9 for r in changed)
            for arm in changed[0]['error']:
                rgb = sum(r['error'][arm]['rgb'] for r in changed)
                severe = sum(r['error'][arm]['severe'] for r in changed)
                summary[arm] = dict(mae=round(rgb/(pixels*3), 6), severe=severe)
        result[tag] = summary
    result['sha256'] = hashlib.sha256(json.dumps(rows, sort_keys=True, separators=(',', ':')).encode()).hexdigest()
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('study', 'captures', 'reference', 'candidate', '--extension'):
        parser.add_argument(name, type=lambda p: Path(p).resolve())
    parser.add_argument('--detail', type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        outcomes = list(measure(args.study, args.captures, args.reference, args.candidate, args.extension, Path(tmp)))
    if args.detail:
        with args.detail.open('x') as stream:
            json.dump(outcomes, stream)
    print(json.dumps(summarize(outcomes), indent=2))
