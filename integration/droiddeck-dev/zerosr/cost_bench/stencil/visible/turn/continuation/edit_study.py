"""Bind the counterfactuals, actual shader and individual bypass records to one study."""
import argparse
import json
from pathlib import Path

from edit_actual import SETS, witness
from edit_hue import summary as hue
from edit_offsets import report as offsets
from edit_onset import observations, report as onset
from edit_review import digest
from edit_shader import MODULES, TREE
from telemetry import require, signed


def collect(folder, build, trial):
    def read(name):
        return json.loads((folder / (name + '.json')).read_bytes())

    signed(build / 'modules.json', MODULES)
    summary = dict(tree=TREE, modules=MODULES)
    for name in SETS:
        proof = witness(folder, trial, name, 'warm')[0]
        actual = read('review-actual-' + name)
        require(all(actual[k] == v for k, v in proof.items()), name + ' mismatched evidence')
        if 'observed' in actual:
            theory = read('blends-' + ('original' if name == 'cut' else name))
            for k in ('groups', 'phases', 'pixels', 'gpu'):
                require(theory[k] == actual['observed'][k], name + ' changed control')
            actual['alternatives'] = {k: v for k, v in theory.items() if k not in ('groups', 'phases', 'pixels', 'gpu')}
        summary[name] = actual
    for name in ('onset', 'light'):
        records = observations(folder / (name + '.jsonl'), folder / (name + '.log'),
                               lighting=name == 'light')
        summary[name] = onset(records)
    summary['hue'] = hue(folder)
    summary['offsets'] = offsets(folder / 'edit-offsets.jsonl', folder / 'edit-offsets.log', 'warm')
    summary['sha256'] = digest(summary)
    return summary


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('folder', 'build', 'trial'):
        parser.add_argument(name, type=Path)
    print(json.dumps(collect(**vars(parser.parse_args())), indent=2))
