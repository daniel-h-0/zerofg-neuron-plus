"""Verify the original suppression, contrast, motion, object and cut matrix before comparing output."""
import argparse
import hashlib
import json
from pathlib import Path
import sys
import tempfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from turn_score import CANDIDATE, SETS, records, renderer, require, sha, summarize


def preserve(study, captures, textures, detail, candidate):
    rows = json.loads(detail.read_bytes())
    signed = json.loads((HERE.parent / 'results.json').read_bytes())
    require(set(rows) == set(SETS) and {k: summarize(v) for k, v in rows.items()} == signed,
            'different historical output')
    reports = {}
    for h in (720, 1080):
        with tempfile.TemporaryDirectory() as tmp, renderer(candidate / f'replay/fg-{h}', 'control', CANDIDATE) as run:
            for name in SETS:
                if name == 'warm' and h == 1080:
                    continue
                previous = [r for r in rows[name] if r['height'] == h]
                inputs = records(name, h, Path(tmp), study, captures, textures)
                digest = hashlib.sha256()
                changed = []
                for n, (r, (meta, a, b, truth)) in enumerate(zip(previous, inputs, strict=True)):
                    packet = hashlib.sha256(bytes((len(truth) + 1, r['seed'])))
                    for data in (a, b, truth):
                        packet.update(data)
                    require(packet.hexdigest() == r['packet'], 'different pair')
                    output = sha(run(a, b, meta.get('reset', True), len(truth)))
                    digest.update(bytes.fromhex(output))
                    if output != r['trial']:
                        changed.append((n, r['seed'], r['group'], r['changed'], output == r['control']))
                reports[f'{name}.{h}'] = dict(pairs=len(previous), digest=digest.hexdigest(), changed=changed)
    return reports


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('study', 'captures', 'textures', 'detail', 'candidate'):
        parser.add_argument(name, type=Path)
    print(json.dumps(preserve(**vars(parser.parse_args())), indent=2))
