"""Evaluate additional, explicitly offset Station pairs with and without real history."""
import argparse
from contextlib import ExitStack
import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import tempfile

import numpy as np

from edit_review import digest, table
from edit_rules import choices
from station_score import TOOLS
from telemetry import CANDIDATE, read_log, renderer, require, sha, signed
from turn_score import control_score, local, metrics

OFFSETS = 'dfdb3e8d1947db8e43f805646377976d4d9139a3506e22b4ba51734a0aeb2084'
SCHEDULE = 'e96693b078dbc00a6c60eb2d287024c90b84eb519dd4a8068f53964af181a980'


def fixtures(study, cache):
    source = study / 'station.py'
    command = study / 'offsets.py'
    signed(source, TOOLS)
    signed(command, OFFSETS)
    payload = subprocess.check_output([sys.executable, '-B', command])
    require(sha(payload) == SCHEDULE, 'unexpected intervals')
    spec = importlib.util.spec_from_file_location('_offset_camera', source)
    fixture = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(fixture)
    frames = [np.frombuffer(f, 'u1').reshape(1080, 1920, 4) for f in fixture.frames('cut', cache)]
    for row in json.loads(payload):
        start, stop = row['start'], row['stop']
        prev = start - (stop-start)
        # Preserve the isolated schedule. A separate pass adds a single
        # real lead of the same duration when available, without padding.
        yield row, None if prev < 0 else frames[prev], frames[start], frames[stop], [frames[i] for i in row['targets']]


def score(study, cache, reference, trial, tmp):
    scorer = control_score.scorer(tmp)
    with ExitStack() as stack:
        def solver(folder):
            return stack.enter_context(renderer(folder / 'replay/fg-1080', 'control', CANDIDATE))
        previous, candidate = solver(reference), solver(trial)
        for meta, lead, a, b, truth in fixtures(study, cache):
            changed = meta['start'] < 12 <= meta['stop']
            n = len(truth)
            isolated = previous(a, b, True, n)
            entry = dict(**meta, boundary=changed, history=lead is not None, cold=sha(isolated))
            if lead is None:
                yield entry
                continue
            # The two solvers must start from an identical source history.
            require(sha(previous(lead, a, True, n)) == sha(candidate(lead, a, True, n)), 'different lead')
            old = previous(a, b, False, n)
            new = candidate(a, b, False, n)
            entry.update(warm=sha(old), trial=sha(new))
            if entry['warm'] != entry['trial']:
                entry['detail'] = [local(x, y, t) for x, y, t in zip(old, new, truth, strict=True)]
                for key, frames in (('before', old), ('after', new)):
                    entry[key] = metrics(scorer, a, b, truth, frames)
            yield entry


def report(rows, log, gate):
    records = table(rows)
    require([r['id'] for r in records] == list(range(116)), 'missing offset')
    traces = iter(read_log(log))
    flags = iter(int(s[5:]) for s in log.read_text().splitlines() if s.startswith('soft='))
    for row in records:
        cold = next(traces)
        require(cold['fresh'], 'expected isolated call')
        row['isolated_cut'] = cold['cut']
        if row['history']:
            lead, other, old, new = (next(traces) for _ in range(4))
            require(lead == other and lead['fresh'] and old == new and not old['fresh'], 'wrong state')
            require(not next(flags) and next(flags) == choices(new)[gate] == ('before' in row), 'wrong decision')
            row['warm_cut'] = new['cut']
            row['cautious'] = choices(new)['cautious']
    require(next(traces, None) is None and next(flags, None) is None, 'extra records')
    results = dict(sha256=digest(records))
    for label, boundary in (('continuous', False), ('edit', True)):
        all_rows = [r for r in records if r['boundary'] == boundary]
        require(len(all_rows) == (46 if boundary else 70), 'missing offsets')
        valid = [r for r in all_rows if r['history']]
        changed = [r for r in valid if 'before' in r]
        part = results[label] = dict(groups=len(all_rows), phases=sum(r['gap']-1 for r in all_rows),
            cold_detected=sum(r['isolated_cut'] for r in all_rows),
            with_lead=len(valid), warm_detected=sum(r['warm_cut'] for r in valid))
        for name, active in [('warm', changed), ('cautious', [r for r in changed if r['cautious']])]:
            section = part[name] = dict(groups=len(active), phases=sum(r['gap']-1 for r in active),
                                        ids=[r['id'] for r in active])
            for metric in ('rgb', 'severe', 'bad_gradient', 'bad_temporal'):
                a, b = [[m[metric] for r in active for m in r[k]] for k in ('before', 'after')]
                section[metric] = dict(before=sum(a), after=sum(b),
                                       losses=sum(y > x for x, y in zip(a, b, strict=True)))
    return results


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    modes = parser.add_subparsers(required=True, dest='action')
    for action, parameters in [('score', ('study', 'cache', 'reference', 'trial')), ('report', ('rows', 'log'))]:
        cmd = modes.add_parser(action)
        for field in parameters:
            cmd.add_argument(field, type=Path)
        if action == 'report':
            cmd.add_argument('--gate', choices=('warm', 'cautious'), default='warm')
    args = vars(parser.parse_args())
    if args.pop('action') == 'score':
        with tempfile.TemporaryDirectory() as tmp:
            for entry in score(**args, tmp=Path(tmp)):
                print(json.dumps(entry), flush=True)
    else:
        print(json.dumps(report(**args), indent=2))
