"""Compare the ordinary and continued-turn GPU paths on the shared fast camera sweep."""
import argparse
from contextlib import ExitStack
import importlib.util
import json
import os
from pathlib import Path
import subprocess
import tempfile

import numpy as np

from edit_evidence import cases
from telemetry import CANDIDATE, renderer, require, sha, signed
from turn_score import METRICS, control_score, metrics

SCRIPT = 'ddfc8f37635f706dbbd6b59b1f128e22ff5d345cbc6c33ea56f39e3e0112cc2a'
SOURCE = '96f6dd96f6e0f076719864566c0566fba80910b938bfa20ed34dedf9f5f42000'


def prep(study, recipe, h, tmp):
    cases.fixture(study)
    path = recipe / 'coast.py'
    source = recipe / 'coast.cpp'
    signed(path, SCRIPT)
    signed(source, SOURCE)
    spec = importlib.util.spec_from_file_location('_coast', path)
    coast = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(coast)
    program = tmp / f'coast-{h}'
    profiles = {'clear': 195, 'block': 15, 'slats': 211, 'rails': 207}
    for scene, seed in profiles.items():
        target = program.with_name(program.name + '-' + scene)
        subprocess.run([os.environ.get('TURNS_CXX', 'g++'), '-std=c++17', '-O3', f'-DRESIDENT_HEIGHT={h}',
                        f'-DCOAST_PROFILE={seed}', '-I', study / 'turns', source, '-o', target], check=True)
    return coast, program


def run(study, recipe, reference, continued, height, tmp):
    h = height
    coast, program = prep(study, recipe, h, tmp)
    with ExitStack() as stack:
        score = control_score.scorer(tmp)
        def stream(tree):
            return stack.enter_context(renderer(tree / f'replay/fg-{h}', 'control', CANDIDATE))
        baseline, candidate = stream(reference), stream(continued)
        for scene in ('clear', 'block', 'slats', 'rails'):
            frames = [np.frombuffer(data, 'u1').reshape(h, h * 16 // 9, 4)
                      for data in coast.frames(program, h, scene)]
            for item in coast.pairs():
                left, right = item['left'], item['right']
                a, b = frames[left], frames[right]
                targets = frames[left+1:right]
                request = a, b, not item['slot'], len(targets)
                current, trial = baseline(*request), candidate(*request)
                scores = {}
                for key, out in [('current', current), ('trial', trial)]:
                    rows = metrics(score, a, b, targets, out)
                    scores[key] = dict(scores=[{m:r[m] for m in METRICS} for r in rows],
                                       repeat=all(np.array_equal(f, b) for f in out), digest=sha(out))
                yield dict(scene=scene, **item, **scores)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('study', 'recipe', 'reference', 'continued'):
        parser.add_argument(name, type=Path)
    parser.add_argument('height', type=int, choices=(720, 1080))
    with tempfile.TemporaryDirectory() as tmp:
        for row in run(**vars(parser.parse_args()), tmp=Path(tmp)):
            print(json.dumps(row), flush=True)
