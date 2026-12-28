"""Move only the withheld evaluation time by ±4% of an input interval."""
import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import subprocess
import tempfile

import numpy as np

from cases import fixture
from turn_score import metrics, METRICS
from probe import CANDIDATE
from rim_replay import renderer, require, sha, evidence
import control_score


def compile_shift(study, h, folder, shift, textured):
    kind = 'reflected' if textured else 'turns'
    source = study / kind / ('grade.cpp' if textured else 'render.cpp')
    if textured:
        require(sha(source.read_bytes()) == '20753eb84f778d37c55ae031b9bafd5ca9322e7114df6b0c909fba5b76a901f1',
                'reflected geometry')
    name = folder / f'{kind}-{h}-{shift}'
    if name.exists():
        return name
    old = 'k / float(gap) - .5f'
    data = source.read_text()
    require(data.count(old) == 1 and shift in (-4, 0, 4, 'fixed'), 'target times')
    new = f'({old}) + ((k == 0 || k == gap) ? 0.0f : {shift}.0f / 100.0f)'
    src = name.with_suffix('.cpp')
    if shift == 'fixed':
        for anchor, code in [('    float cc =', '    PathAxis pose(time,shift,roll,W,f,seed);'),
                             ('            float cast =', '            pose.apply(ux,uy,X,Y,Z);')]:
            require(data.count(anchor) == 1, 'camera hook')
            data = data.replace(anchor, code + '\n' + anchor)
        data = '#include "all_axes.h"\n' + data
    elif shift:
        data = data.replace(old, new)
    src.write_text(data)
    compiler = os.environ.get('REFLECTED_CXX' if textured else 'TURNS_CXX', 'g++')
    flags = ['-ffp-contract=off'] if textured else []
    if shift == 'fixed':
        flags.extend(['-I', Path(__file__).resolve().parent, '-I', study / 'turns'])
    subprocess.run([compiler, '-std=c++17', '-O3', *flags, f'-DRESIDENT_HEIGHT={h}',
                    src, '-o', name], check=True)
    return name


def shifted(record, folder, study, textures, delta):
    h, gap, seed = (record[k] for k in ('height', 'gap', 'seed'))
    turns = fixture(study)
    texture = record['group'].startswith('textured')
    orientation = record.get('orientation', 'normal')
    # Reversing the source interval also reverses its time offset.
    shift = -delta if orientation == 'reverse' and delta != 'fixed' else delta
    program = compile_shift(study, h, folder, shift, texture)
    if texture:
        spec = importlib.util.spec_from_file_location('reflected', study / 'reflected/schedule.py')
        schedule = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(schedule)
        name, fingerprint = list(evidence()['textures'][str(h)].items())[(seed // 4) % 2]
        image = (textures / f'{name}-{h}.rgba').read_bytes()
        require(sha(image) == fingerprint, 'texture')
        raw = schedule.render(program, h, seed, image)
    elif 'kind' in record:
        raw = turns.render(program, h, record['kind'], seed, orientation)
    else:
        cfg = seed, record['dx'], record['spin'], 0, gap
        packet = subprocess.check_output([program, *map(str, cfg)])
        size = h * (h * 16 // 9) * 4
        require(packet[:2] == bytes((gap, seed)) and len(packet) == 2 + (gap + 1) * size, 'axis targets')
        raw = packet[2:2 + size], packet[2 + size:2 + 2 * size], packet[2 + 2 * size:]
    x, y, t = [np.frombuffer(data, np.uint8).reshape(-1, h, h * 16 // 9, 4) for data in raw]
    return x[0], y[0], t


def replay(rows, candidate, study, textures, folder):
    score = control_score.scorer(folder)
    for h in (720, 1080):
        with renderer(candidate / f'replay/fg-{h}', 'control', CANDIDATE) as run:
            for row in rows:
                if row['height'] != h or not row['changed']:
                    continue
                require(row['cut'] and row.get('reset', True), 'unexpected timing input')
                a, b, early = shifted(row, folder, study, textures, -4)
                aa, bb, late = shifted(row, folder, study, textures, 4)
                require(np.array_equal(a, aa) and np.array_equal(b, bb), 'shift changed endpoints')
                require([sha(a), sha(b)] == row['endpoints'], 'changed real endpoints')
                x = np.stack([b] * (row['gap'] - 1))
                y = run(a, b, True, row['gap'] - 1)
                # Signed output equality also checks the observed endpoints
                # independently of the two timing-adjusted targets.
                require(sha(x) == row['control'] and sha(y) == row['trial'], 'changed output')
                for delta, truth in ((-4, early), (4, late)):
                    left = metrics(score, a, b, truth, x)
                    right = metrics(score, a, b, truth, y)
                    for phase, (old, new) in enumerate(zip(left, right, strict=True), 1):
                        yield dict(shift=delta, height=h, group=row['group'], seed=row['seed'],
                                   phase=phase, old=old, new=new)


def summarize(rows):
    result = {}
    for shift in (-4, 4):
        group = [r for r in rows if r['shift'] == shift]
        require(group, 'no changed phases')
        totals = {k: {m: sum(r[k][m] for r in group) for m in METRICS} for k in ('old', 'new')}
        losses = []
        for row in group:
            worse = [k for k in METRICS if row['new'][k] > row['old'][k]]
            if worse:
                losses.append([row['height'], row['group'], row['seed'], row['phase'], worse])
        result[str(shift)] = dict(frames=len(group), losses=losses, **totals)
    result['sha256'] = hashlib.sha256(json.dumps(rows, sort_keys=True, separators=(',', ':')).encode()).hexdigest()
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('rows', 'candidate', 'study', 'textures'):
        parser.add_argument(key, type=lambda p: Path(p).resolve())
    args = parser.parse_args()
    source = json.loads(args.rows.read_text())
    records = [r for group in source.values() for r in group]
    with tempfile.TemporaryDirectory() as tmp:
        output = list(replay(records, args.candidate, args.study, args.textures, Path(tmp)))
    print(json.dumps(summarize(output), indent=2))
