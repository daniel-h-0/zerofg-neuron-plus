"""Rebuild paired camera estimates with optional host-only vote readback."""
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
from dispatch_option import build, compile_stage, require, shader
from rebuild import change, compile_shaders, prepare_shaders
from vote_probe import WHOLE_TREE, option
from lens_readback import inject

ARMS = ('whole', 'limit', 'rows', 'duo')
FILES = {
    'lens-limit.patch': '725d45add1caa9d6bcf261ecd18c6b4f1db60cd095b21cf03dc0f6b38aa66feb',
    'lens-rows.patch': '7b28b782ec945b84a5bf52f68ad355c6c64eed3a6120fa199b98c82c8a41d9e1',
    'lens-duo.patch': '6c9ac96b5fc2535516c72e5214b57818806296369bf9517d959a39a576c814ce',
    'lens-modules.json': 'db84458c4151c40be4f1cbb8c4f661098beb088f10f68a8a35d2b92039c803e3',
    'lens_readback.py': 'fc099cc33cad2701e03b9b35ff9e280e38ae27f5e78c78a750b7c2f3310f695b',
    'camera-trace.h': '65a683d9df0cd3b0957dee83ecc2d4bd0c34266c1d3cfbcd029d3b788052621b',
}
PACKET = '4aa2284fe81d1b92d4fae039b2e9a6d15dda58363e9d2fd486e97572d0203002'
NOTES = {'fg-720': 'fc8593e0f1f6c3e451c719cde2d42d67a7d08f66',
         'fg-1080': '01754980b5d305a4779e593d272fec532b407e43'}


def receipt():
    for name, digest in FILES.items():
        require(build.digest(HERE / name) == digest, 'source or shader receipt ' + name)
    return json.loads((HERE / 'lens-modules.json').read_text())


def table(whole, out, target):
    expected = receipt()
    require(build.tree_digest(whole) == WHOLE_TREE and whole == out / 'whole', 'whole control')
    codes, lines = [], []
    for arm in ARMS:
        tree = out / arm
        if arm != 'whole':
            shutil.copytree(out / 'limit' if arm == 'rows' else whole, tree)
            patch = HERE / f'lens-{arm}.patch'
            subprocess.run(['git', 'apply', '--no-index', patch], cwd=tree, check=True)
            compile_stage(tree, 'df_cam', 'df_cam', ['ZFG_DF_CLIST_COUNT'])
        path = shader(tree, 'df_cam')
        binary = build.binary(path.read_bytes())
        require(hashlib.sha256(binary).hexdigest() == expected[arm], arm + ' camera')
        codes.append(binary)
        lines.append('static const uint32_t variant_' + arm + '[] = ' + path.read_text().split('[] = ', 1)[1])
        lines.append('static const Module table_' + arm + '[] = {{variant_' + arm + ',sizeof variant_' + arm + '}};\n')
    lines.append('static const Module* const variants[] = {' + ','.join('table_' + k for k in ARMS) + '};\n')
    lines.append('static const char* const labels[] = {' + ''.join('"' + k + '",' for k in ARMS) + '};\n')
    lines.append(f'constexpr int count = {len(ARMS)};\nconstexpr int nstages = 1;\n')
    require(len(codes) == len(set(codes)) == 4, 'missing or duplicate module')
    target.write_text(''.join(lines))
    return codes


def android(out, ndk):
    manifest = HERE / 'lens.sha256'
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
    text = change(trials.read_text(), 'const auto required=(!transfer&&!packed)?42u:21u;', 'const auto required=1u;')
    text = change(text, '#if KIT_HEIGHT==720', '#if 0', 3)
    if edge:
        main.write_text(change(main.read_text(), 'H=KIT_HEIGHT,W=H*16/9',
                               'H=KIT_HEIGHT==720?80:67,W=KIT_HEIGHT==720?66:97'))
        i = text.index('    load();')
        text = text[:i] + (HERE.parent / 'halo-edges.h').read_text() + text[text.index('#endif', i):]
    trials.write_text(text)
    if not (ndk or edge):
        inject(kit)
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
