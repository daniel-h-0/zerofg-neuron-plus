"""Aggregate observations from the unchanged GPU shader. No edits are forced in the renderer."""
import argparse
import json
from pathlib import Path

from edit_rules import choices
from splice_score import summarize
from telemetry import read_log, require, sha


def digest(rows):
    return sha(json.dumps(rows, sort_keys=True, separators=(',', ':')).encode())


def table(path):
    return [json.loads(line) for line in path.read_text().splitlines()]


def proof(rows, log):
    features = read_log(log)
    raw = [line for line in log.read_text().splitlines() if line.startswith('decision=')]
    observed = list(zip(rows, features, strict=True))
    return dict(pairs=len(rows), input_output=digest(rows), decision_words=digest(raw)), observed


def audit(rows):
    factors = [r.get('gap', r.get('phases', 0)+1) - 1 for r, _ in rows]
    values = [choices(q) for _, q in rows]
    first = values[0]
    return dict(groups=len(rows), phases=sum(factors), detected=sum(q['cut'] for _, q in rows),
                detected_phases=sum(q['cut']*n for (_, q), n in zip(rows, factors, strict=True)),
                added={k: sum(v[k] for v in values) for k in first},
                added_phases={k: sum(v[k]*n for n, v in zip(factors, values, strict=True)) for k in first})


def summary(name, source, log, reference=None):
    rows = json.loads(source.read_bytes()) if name == 'station' else table(source)
    entry, evidence = proof(rows, log)
    def group(label, select):
        subset = [pair for pair in evidence if select(pair[0])]
        entry[label] = audit(subset)
        return subset
    if name == 'station':
        data = table(reference)
        target = json.loads(Path(__file__).with_name('station.json').read_bytes())
        require(digest(data) == target['sha256'], 'different Station baseline')
        for (r, q), original in zip(evidence, data, strict=True):
            require(r['id'] == original['id'] and r['output'] == original['output']
                    and q['cut'] == original['autoCut'], 'different recorded picture')
        edits = group('edit', lambda r: r['change'])
        other = group('continuous', lambda r: not r['change'])
        require(len(edits) == 9 and len(other) == 213, 'incomplete Station')
        for label, sample in [('edits', edits), ('continuous', other)]:
            fields = ('corr', 'flow', 'lit_corr', 'dark', 'matches', 'shift', 'support', 'cost')
            ranges = {}
            for key in fields:
                vals = [q[key] for _, q in sample if q[key] is not None]
                ranges[key] = [round(fn(vals), 6) for fn in (min, max)]
            entry[label + '_range'] = ranges
        entry['details'] = [dict(id=r['id'], left=r['left'], right=r['right'], fresh=bool(q['fresh']),
                                 accepted=[k for k, v in choices(q).items() if v]) for r, q in edits]
    elif name == 'splices':
        require([r['id'] for r in rows] == list(range(216)), 'reordered splices')
        entry['witnesses'] = summarize(rows, [q for _, q in evidence])
        group('edit', lambda r: r['role'] == 'edit')
        group('continuous', lambda r: r['role'] != 'edit')
    elif name.startswith('challenge'):
        require([r['id'] for r in rows] == list(range(96)), 'missing synthetic pair')
        group('continuous', lambda r: True)
        for layer in range(1, 5):
            group('layer' + str(layer), lambda r: r['layer'] == layer)
    elif name.startswith('coast'):
        require(len(rows) == 104, 'incomplete tracks')
        group('continuous', lambda r: True)
        for scene in ('clear', 'block', 'slats', 'rails'):
            sample = group(scene, lambda r: r['scene'] == scene)
            entry[scene]['continued_holds'] = sum((r['gap']-1)*r['trial']['repeat'] for r, _ in sample)
            require(all(q['cut'] == r['current']['repeat'] for r, q in sample), 'hold mismatch')
            height = int(name[5:])
            pixels = height * (height * 16 // 9)
            for gap in (2, 3, 4):
                selected = [r for r, _ in sample if r['gap'] == gap]
                before, after = [[m for r in selected for m in r[k]['scores']] for k in ('current', 'trial')]
                require(len(before) == len(after) == 24//gap*(gap-1), 'incomplete coast phases')
                def marks(data):
                    values = {k: sum(r[k] for r in data) for k in ('rgb', 'severe', 'bad_temporal', 'bad_gradient')}
                    return dict(**values, mae=round(values['rgb'] / (3*pixels*len(data)), 6))
                entry[scene][str(gap)] = dict(
                    before=marks(before), after=marks(after), phases=len(before),
                    better=sum(b['rgb'] < a['rgb'] for a, b in zip(before, after)),
                    worse=sum(b['rgb'] > a['rgb'] for a, b in zip(before, after)))
    else:
        require(len(rows) == (288 if name == 'development' else 432), 'missing history')
        for index, (r, q) in enumerate(evidence):
            require(r['slot'] == index % 3 and q['fresh'] == (r['slot'] == 0), 'broken history')
        for label, slot in [('before', 0), ('edit', 1), ('after', 2)]:
            group(label, lambda r: r['slot'] == slot)
        edits = group('masked', lambda r: r['slot'] == 1 and r['mask'])
        entry['masked_distinct_pairs'] = len({r['endpoints'] for r, _ in edits})
        all_edits = [(r, q) for r, q in evidence if r['slot'] == 1]
        entry['clips'] = sorted({r['left'] for r, _ in all_edits})
        entry['distinct_edit_pairs'] = len({r['endpoints'] for r, _ in all_edits})
        entry['distinct_direction'] = len({(r['left'], r['right']) for r, _ in all_edits})
        entry['distinct_detection'] = {}
        for key in ('cut', 'warm', 'cautious'):
            def active(q):
                return q['cut'] if key == 'cut' else choices(q)[key]
            chosen = [r for r, q in all_edits if active(q)]
            entry['distinct_detection'][key] = dict(
                endpoints=len({r['endpoints'] for r in chosen}),
                ordered_clips=len({(r['left'], r['right']) for r in chosen}),
                unordered_clips=len({tuple(sorted((r['left'], r['right']))) for r in chosen}))
    return entry


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('folder', type=Path)
    parser.add_argument('--coast', action='store_true')
    args = parser.parse_args()
    root = args.folder
    result = {'station': summary('station', root/'trace-station.json', root/'trace-station.log',
                                  root/'station-reference.jsonl')}
    sources = {'splices': 'splice-gpu', 'development': 'edit-development', 'evaluation': 'edit-evaluation',
               'challenge720': 'edit-held-720', 'challenge1080': 'edit-held-1080'}
    if args.coast:
        sources.update(coast720='coast-gpu-720', coast1080='coast-gpu-1080')
    for name, prefix in sources.items():
        result[name] = summary(name, root/(prefix+'.jsonl'), root/(prefix+'.log'))
    print(json.dumps(result, indent=2))
