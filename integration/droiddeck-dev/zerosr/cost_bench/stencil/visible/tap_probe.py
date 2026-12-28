"""Rebuild two exact clamp shortcuts and a reordered boundary decision."""
import argparse
from pathlib import Path
import shutil
import subprocess

from rim_probe import HERE, android, build, change, compile_stage, compile_shaders, inputs
from rim_probe import prepare_shaders, require, shader, stages, table
from subset import IDS
from vote_probe import WHOLE_TREE, option

ARMS = ('whole', 'still', 'texel', 'ahead')
EXACT = ARMS[:3]
PACKET = '3c63c27a0644474639e05943ff13b5892ec15337829aee8b7a5770c776900d3f'
MODS = '03c49a71d7425fcbbca15bfd9700cf46c49e8a00e1fd6cd0161f34a59f9b1edb'
NOTES = {'fg-720': 'fb4424fad9e5c2d815d12380937844bd83185cd6',
         'fg-1080': 'aca07a6bc5cf98a91ea53d6d0fff77bc2967ecf8'}
PATCHES = {'still': '1781ee8b1a2aeee1b524757e83a572aab93556ec4feff80f7a1905c4798d1c13',
           'texel': '5040a613758415aceb9faeebd52f1f98e25ab43f40199fc07ab995425e875f7e',
           'ahead': '91f08762b713fae5d0569bedeeb0a6d98781ef6bd606850695df8b151874ae54'}


def modules(whole, trial, arm):
    require(build.tree_digest(whole) == WHOLE_TREE, 'whole control')
    require(arm in ARMS and trial.name == arm and trial.parent == whole.parent, 'unexpected trial')
    if arm != 'whole':
        patch = HERE / f'tap-{arm}.patch'
        require(build.digest(patch) == PATCHES[arm], 'unexpected shader patch')
        shutil.copytree(whole, trial)
        subprocess.run(['git', 'apply', '--no-index', patch], cwd=trial, check=True)
    else:
        require(whole == trial, 'wrong control folder')
    result = {}
    for name, src, flags in stages():
        if src != 'df_final':
            continue
        if arm != 'whole':
            compile_stage(trial, name, src, flags)
        path = shader(trial, name)
        result[name] = (path, build.binary(path.read_bytes()))
    return result


def harness(kit, edge):
    trials = kit / 'trials.h'
    if edge:
        text = change(trials.read_text(), 'const auto required=(!transfer&&!packed)?42u:21u;',
                      'const auto required=(!transfer&&!packed)?10u:5u;')
        text = change(text, '#if KIT_HEIGHT==720', '#if 0', 3)
        main = kit / 'kit.cc'
        main.write_text(change(main.read_text(), 'H=KIT_HEIGHT,W=H*16/9',
                               'H=KIT_HEIGHT==720?80:67,W=KIT_HEIGHT==720?66:97'))
        i = text.index('    load();')
        text = text[:i] + (HERE.parent / 'dispatch/halo-edges.h').read_text() + text[text.index('#endif', i):]
    else:
        packet = kit / 'packets.h'
        packet.write_text(change(packet.read_text(), 'clip_count=20', f'clip_count={len(IDS)}'))
        text = change((HERE / 'edge-cost.h').read_text(),
                      'MUST(results[2].frames[p]==x && results[1].frames[p]==results[3].frames[p]);',
                      'MUST(results[1].frames[p]==x && results[2].frames[p]==x);')
        text = change(text, 'const Frame& y=results[1].frames[p];', 'const Frame& y=results[3].frames[p];')
        text = change(text, 'results[1].frames[p-1]', 'results[3].frames[p-1]', 2)
    trials.write_text(text)


def replay(joined, dd, out, ndk=None, edge=False):
    inputs()
    require(not any(out.is_relative_to(p) for p in (joined, dd, HERE.parent)), 'isolated build')
    require(not ndk or not edge, 'software-only edge cases')
    kit = out / 'kit'
    kit.mkdir(parents=True)
    whole = out / 'whole'
    option(joined, whole, 'whole')
    receipt = HERE / 'tap-modules.json', MODS

    def variants(*args):
        return table(*args, arms=EXACT if edge else ARMS, compile_arm=modules, receipt_file=receipt)

    code = prepare_shaders(whole, out, kit, not ndk, table=variants)
    harness(kit, edge)
    compile_shaders(whole, dd, out, kit, ndk)
    for h in (720, 1080):
        data = (out / f'replay/fg-{h}').read_bytes()
        require(all(item in data for item in code), 'missing linked shader')
    if ndk:
        android(out, ndk, manifest=HERE / 'tap.sha256', packet=PACKET, notes=NOTES)
    require(build.tree_digest(whole) == WHOLE_TREE, 'changed control')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('joined', 'dd', 'output'):
        parser.add_argument(key, type=lambda p: Path(p).resolve())
    parser.add_argument('--ndk', type=Path)
    parser.add_argument('--edge', action='store_true')
    args = parser.parse_args()
    replay(args.joined, args.dd, args.output, args.ndk, args.edge)
