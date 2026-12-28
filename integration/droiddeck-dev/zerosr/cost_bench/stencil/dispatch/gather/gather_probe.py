"""Build deferred endpoint and shared center-flow controls on the paired camera export."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / 'search'))
from strike_probe import DUO, build, change, compile_shaders, compile_stage, duo_tree, holdout
from strike_probe import measured_program, prepare_shaders, require, shader
from dispatch_option import stages
from vote_probe import table

ARMS = ('duo', 'late', 'tile', 'pair')
PACKET = 'ac1da3a12045eacb209fb4b2cc9fa2b2c85a209d887a2c0d9b4b84ed35d1cf77'
NOTES = {'fg-720': '176e76bbeadfc1c2f596f015b8c100735b9877f4',
         'fg-1080': '51b9c1eacbcdba852279dc7c7c6645d00ee16053'}
FILES = {
    'gather.sha256': PACKET,
    'grouped-modules.json': 'af7af1762cacacb79d0960bc1448312d47c41d148e7b0e0c2e86a1cef7722fbf',
    'grouped.patch': '44c9acbe41c3e750eec577d3beaddf82d01d2854a7d3d126a734bf4053122ebd',
    'integer-modules.json': '707a11cf7992cc22f163dcc88fd13b8a65b9df5127a93be5acd616e6fa57b974',
    'integer.patch': '69a67b10b839998e5f70bbaf19f9ed0b357154a420bdda220621fedcd05f997d',
}


def receipt(integer=False):
    for name, sha in FILES.items():
        require(build.digest(HERE / name) == sha, 'changed shader control ' + name)
    return json.loads((HERE / ('integer-modules.json' if integer else 'grouped-modules.json')).read_text())


def late(text):
    start = text.index('    vec3 centerA = texelFetch(')
    stop = text.index('    vec2 t0 = 0.25 * (motionB - motionA);', start)
    text = text[:start] + text[stop:]
    text = change(text, 'vec3 here_a = centerA, here_b = centerB, differ',
                  'vec3 here_a = texelFetch(realA, ivec2(x, y), 0).rgb, '
                  'here_b = texelFetch(realB, ivec2(x, y), 0).rgb, differ', 2)
    return change(text, '    // unfiltered endpoints separate. Share them with the hold and blend.',
                  '    // unfiltered endpoints separate until placement or a nonzero blend.')


def option(tree, out, arm, integer=False):
    expected = receipt(integer)
    require(build.tree_digest(tree) == DUO, 'changed camera control')
    if arm != 'duo':
        shutil.copytree(tree, out)
    if arm in ('tile', 'pair'):
        patch = HERE / ('integer.patch' if integer else 'grouped.patch')
        subprocess.run(['git', 'apply', '--no-index', patch], cwd=out, check=True)
    if arm in ('late', 'pair'):
        path = out / 'shaders/df/df_final.comp'
        path.write_text(late(path.read_text()))
    modules = {}
    for name, src, flags in stages():
        if src != 'df_final':
            continue
        compile_stage(out, name, src, flags)
        path = shader(out, name)
        code = build.binary(path.read_bytes())
        require(hashlib.sha256(code).hexdigest() == expected[arm][name], 'changed shader ' + name)
        modules[name] = (path, code)
    require(len(modules) == 4, 'missing final shader')
    return modules


def android(out, ndk):
    hashes = dict(line.split()[::-1] for line in (HERE / 'gather.sha256').read_text().splitlines())
    strip = ndk / 'toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip'
    with tempfile.TemporaryDirectory() as tmp:
        for name in NOTES:
            path = Path(tmp) / name
            subprocess.run([strip, '--strip-all', out / 'replay' / name, '-o', path], check=True)
            print(name, build.digest(path), measured_program(name, path.read_bytes(), hashes[name], NOTES))


def replay(joined, dd, out, ndk=None, mode='audit', integer=False):
    require(not any(out.is_relative_to(p) for p in (joined, dd, HERE.parent.parent)), 'isolated build')
    require(not ndk or (mode == 'audit' and not integer), 'software controls only')
    kit = out / 'kit'
    kit.mkdir(parents=True)
    duo = duo_tree(joined, out)

    def variants(tree, work, target):
        return table(tree, work, target, ARMS, variant=lambda *args: option(*args, integer=integer))

    data = prepare_shaders(duo, out, kit, not ndk, table=variants)
    main, trials = kit / 'kit.cc', kit / 'trials.h'
    text = change(trials.read_text(), 'const auto required=(!transfer&&!packed)?42u:21u;',
                  'const auto required=(!transfer&&!packed)?10u:5u;')
    text = holdout(text, kit) if mode == 'real' else change(text, '#if KIT_HEIGHT==720', '#if 0', 3)
    if mode in ('edge', 'odd'):
        size = ('H=KIT_HEIGHT==720?80:67,W=KIT_HEIGHT==720?66:97' if mode == 'edge' else
                'H=KIT_HEIGHT==720?173:137,W=KIT_HEIGHT==720?811:1609')
        main.write_text(change(main.read_text(), 'H=KIT_HEIGHT,W=H*16/9', size))
        i = text.index('    load();')
        text = text[:i] + (HERE.parent / 'halo-edges.h').read_text() + text[text.index('#endif', i):]
    trials.write_text(text)
    compile_shaders(duo, dd, out, kit, ndk)
    for h in (720, 1080):
        code = (out / f'replay/fg-{h}').read_bytes()
        require(all(module in code for module in data), 'missing linked shader')
    require(build.tree_digest(duo) == DUO, 'changed control')
    if ndk:
        android(out, ndk)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('joined', 'dd', 'out'):
        parser.add_argument(key, type=lambda p: Path(p).resolve())
    parser.add_argument('--integer', action='store_true')
    parser.add_argument('--mode', choices=('edge', 'odd', 'audit', 'real'), default='audit')
    parser.add_argument('--ndk', type=lambda p: Path(p).resolve())
    args = parser.parse_args()
    replay(args.joined, args.dd, args.out, args.ndk, args.mode, args.integer)
