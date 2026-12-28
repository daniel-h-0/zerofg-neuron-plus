"""Rebuild three HUD read-sharing experiments against the measured integer-center library."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from check_startup import measured_program
from dispatch_option import build, compile_stage, require, shader, stages
from rebuild import change, compile_shaders, prepare_shaders
from vote_probe import WHOLE_TREE, holdout, option

ARMS = ('whole', 'stamp', 'cache', 'twin')
PATCHES = {'stamp': '46e4e5fc35f4a8dd95bdec22d4d786052649476bae5c17a2e20eba900da9b4bc',
           'cache': '81d1681365277cb741d9a50d76f794536885699f7efe18ec137ec95c520185d9',
           'twin': 'fc649e72f765ec31172734914327e897ada90f76646ef22419efdf4c496ccce9'}
MODULES = '503ccf2bd043ed19b6a8c8538d4ab1ee65898b61d88f0306db1cdacb6d9af2f3'
PACKET = 'c6f9e682b01963bdcdf2e46de66b5b7f014243acbd5e6fce0e4ad1bc7fef1c9a'
NOTES = {'fg-720': 'e0c4d8da7e260c120387538a572fb8f4920ce964',
         'fg-1080': 'e7048bb589e0a0461f763abbd2c246c4265603ea'}


def receipt():
    path = HERE / 'badge-modules.json'
    require(build.digest(path) == MODULES, 'shader receipt')
    for key, expected in PATCHES.items():
        require(build.digest(HERE / f'badge-{key}.patch') == expected, key + ' source')
    return json.loads(path.read_text())


def table(whole, out, target):
    expected = receipt()
    require(build.tree_digest(whole) == WHOLE_TREE and whole == out / 'whole', 'whole control')
    codes, lines = [], []
    for arm in ARMS:
        entries = []
        tree = out / arm
        if arm != 'whole':
            shutil.copytree(out / 'cache' if arm == 'twin' else whole, tree)
            patch = HERE / f'badge-{arm}.patch'
            subprocess.run(['git', 'apply', '--no-index', patch], cwd=tree, check=True)
        for name, src, flags in stages():
            if arm != 'whole':
                compile_stage(tree, name, src, flags)
            path = shader(tree, name)
            binary = build.binary(path.read_bytes())
            require(hashlib.sha256(binary).hexdigest() == expected[arm][name], arm + ' ' + name)
            codes.append(binary)
            key = arm + '_' + name
            lines.append('static const uint32_t ' + key + '[] = ' + path.read_text().split('[] = ', 1)[1])
            entries.append('{' + key + ',sizeof ' + key + '}')
        lines.append('static const Module table_' + arm + '[] = {' + ','.join(entries) + '};\n')
    lines.append('static const Module* const variants[] = {' + ','.join('table_' + k for k in ARMS) + '};\n')
    lines.append('static const char* const labels[] = {' + ','.join('"' + k + '"' for k in ARMS) + '};\n')
    lines.append(f'constexpr int count={len(ARMS)},nstages=6;\n')
    # The standalone cleanup cache uses the control's four final modules.
    # Its extension to both passes uses the same two cleanup modules.
    require(len(codes) == 24 and len(set(codes)) == 18, 'missing or duplicate module')
    target.write_text(''.join(lines))
    return codes


def android(out, ndk):
    manifest = HERE / 'badge.sha256'
    require(build.digest(manifest) == PACKET, 'packet receipt')
    hashes = dict(line.split()[::-1] for line in manifest.read_text().splitlines())
    strip = ndk / 'toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip'
    with tempfile.TemporaryDirectory() as tmp:
        for name in NOTES:
            path = Path(tmp) / name
            subprocess.run([strip, '--strip-unneeded', out / 'replay' / name, '-o', path], check=True)
            print(name, build.digest(path), measured_program(name, path.read_bytes(), hashes[name], NOTES))


def replay(joined, dd, out, ndk=None, edge=False):
    require(not any(out.is_relative_to(p) for p in (joined, dd, HERE.parent.parent)), 'isolated build')
    require(not ndk or not edge, 'software-only edge cases')
    kit = out / 'kit'
    kit.mkdir(parents=True)
    whole = out / 'whole'
    option(joined, whole, 'whole')
    modules = prepare_shaders(whole, out, kit, not ndk, table=table)
    main, trials = kit / 'kit.cc', kit / 'trials.h'
    if edge:
        main.write_text(change(main.read_text(), 'H=KIT_HEIGHT,W=H*16/9',
                               'H=KIT_HEIGHT==720?80:67,W=KIT_HEIGHT==720?66:97'))
        text = change(trials.read_text(), '#if KIT_HEIGHT==720', '#if 0', 3)
        i = text.index('    load();')
        text = text[:i] + (HERE.parent / 'halo-edges.h').read_text() + text[text.index('#endif', i):]
    else:
        text = holdout(trials.read_text(), kit)
    trials.write_text(text)
    compile_shaders(whole, dd, out, kit, ndk)
    for h in (720, 1080):
        program = (out / f'replay/fg-{h}').read_bytes()
        require(all(code in program for code in modules), 'missing linked shader')
    if ndk:
        android(out, ndk)
    require(build.tree_digest(whole) == WHOLE_TREE, 'changed whole control')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('joined', 'dd', 'output'):
        parser.add_argument(key, type=lambda p: Path(p).resolve())
    parser.add_argument('--ndk', type=Path)
    parser.add_argument('--edge', action='store_true')
    args = parser.parse_args()
    replay(args.joined, args.dd, args.output, args.ndk, args.edge)
