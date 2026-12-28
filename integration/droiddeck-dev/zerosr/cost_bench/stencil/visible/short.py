"""Check visibility shortcuts against the same Detail frames and its observed problem clips."""
import argparse
import csv
import json
from pathlib import Path
import shutil
import subprocess

import rim_probe
import rim_replay
import rim_score
import tap_probe

from rim_probe import HERE, build, change, compile_shaders, compile_stage, prepare_shaders, require, shader, stages

ARMS = ('control', 'ahead', 'axis', 'foot', 'cached', 'spread')
FOCUS = ('b_pan_r1', 'b_walk_r1', 'c_walk_r1', 'f_level_r1', 'f_turn_r1', 'h1_r1', 'sky13walk', 'aceapproach')
MODULES = 'c23deac81ead51c69e6c06f48f0ba05be67b220c13dfc1bfda01a467454e76cb'
PATCHES = {'axis': 'a0ad5993871340d1acad3700c009d772a7c07659159cd090339d850301c77484',
           'foot': '1921dfc0b8ce5827a90e26969eb6d49977f414a24107ec93900bd9d9d768de7e',
           'cached': 'edfaec600638aaee1f13f4e41459e4794dba7a656a0362fbf04ec64b8f025f23',
           'spread': '9a7d3adb55344fe22d31a7755f99b7799f0a52ddb85f2a40aa135a91482e1b0a'}


def variant(joined, tree, arm):
    if arm == 'control':
        return rim_probe.modules(joined, tree, arm)
    if arm == 'ahead':
        return tap_probe.modules(tree.parent / 'whole', tree, arm)
    source = 'foot' if arm in ('cached', 'spread') else 'ahead'
    patch = HERE / f'short-{arm}.patch'
    require(build.digest(patch) == PATCHES[arm], 'different shader patch')
    shutil.copytree(tree.parent / source, tree)
    subprocess.run(['git', 'apply', '--no-index', patch], cwd=tree, check=True)
    entries = {}
    for name, src, flags in stages():
        if src == 'df_final':
            compile_stage(tree, name, src, flags)
            path = shader(tree, name)
            entries[name] = path, build.binary(path.read_bytes())
    return entries


def rebuild(joined, dd, out):
    rim_probe.inputs()
    require(not any(out.is_relative_to(p) for p in (joined, dd, HERE.parent)), 'isolated build')
    kit = out / 'kit'
    kit.mkdir(parents=True)
    tap_probe.option(joined, out / 'whole', 'whole')

    def table(*args):
        return rim_probe.table(*args, arms=ARMS, compile_arm=variant,
                               receipt_file=(HERE / 'short-modules.json', MODULES))

    modules = prepare_shaders(joined, out, kit, True, table=table)
    main = kit / 'kit.cc'
    main.write_text(change(main.read_text(), '#include "trials.h"', '#include "stream.h"'))
    shutil.copyfile(HERE / 'stream.h', kit / 'stream.h')
    compile_shaders(joined, dd, out, kit, None)
    binary = (out / 'replay/fg-720').read_bytes()
    require(all(code in binary for code in modules), 'missing module')


def render(out, textures, reflected, capture):
    charts = rim_replay.projected(textures, reflected, *rim_replay.SETS['remaining'])
    clips = (r for r in rim_replay.recordings(capture) if r[0] in FOCUS and r[1] // (len(r[5]) + 1) < 5)
    for name, records in (('new', charts), ('real', clips)):
        with (out / (name + '.csv')).open('x') as stream:
            rim_replay.screen(out / 'replay/fg-720', records, ARMS[1:], name, stream, choices=ARMS)


def analyze(out, full):
    path = HERE / 'results.json'
    require(build.digest(path) == 'b11b7bf86c63b342adefd10b7543f46640353244748f95b7be66ba5c76f84601',
            'full results')
    require(json.dumps(rim_score.report(full), indent=2) + '\n' == path.read_text(), 'full controls')
    result = {}
    for name, domain in (('new', 'remaining'), ('real', 'recordings')):
        keys = [k for k in rim_score.schedule(domain)
                if name == 'new' or (k[0] in FOCUS and k[1] // k[2] < 5)]
        with (out / (name + '.csv')).open() as stream:
            rows = list(csv.DictReader(stream))
        with (full / (domain + '.csv')).open() as stream:
            original = {(r['clip'], r['start'], r['gap'], r['phase']): r
                        for r in csv.DictReader(stream) if r['arm'] == 'detail'}
        for row in rows:
            require(row['dataset'] == name, 'wrong packet')
            row['dataset'] = domain
            ref = original[row['clip'], row['start'], row['gap'], row['phase']]
            for field in rim_score.CHECKS:
                if field != 'candidate' or row['arm'] == 'ahead':
                    require(row[field] == ref[field], 'different controls or Ahead output')
            if row['arm'] == 'ahead':
                require(all(row[k] == ref[k] for k in ('worst', 'best', *rim_score.ADDITIVE)), 'scores')
        report = rim_score.score(rows, domain, ARMS[1:], subset=keys)
        result[name] = {}
        for arm, data in report.items():
            clips = data.get('clips', {})
            result[name][arm] = dict(replay=data['replay'], **data['all'],
                                     intervals=data['intervals']['all'], losses=data['losses'],
                                     regressed={k: [r['delta'], r['adj']] for k, r in clips.items()
                                                if r['delta'] > 0 or r['adj'] > 0})
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=lambda p: Path(p).resolve())
    parser.add_argument('--build', type=Path, nargs=2, metavar=('JOINED', 'DD'))
    parser.add_argument('--render', type=Path, nargs=3, metavar=('TEXTURES', 'REFLECTED', 'CAPTURE'))
    parser.add_argument('--score', type=Path, metavar='FULL_TRIALS')
    args = parser.parse_args()
    if args.build:
        rebuild(*(p.resolve() for p in args.build), args.output)
    if args.render:
        render(args.output, *args.render)
    if args.score:
        print(json.dumps(analyze(args.output, args.score), indent=2))
