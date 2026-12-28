"""Replay three exact sample-reuse trials on the measured camera path."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / 'camera'))
import lens_probe as camera
from lens_probe import build, change, compile_shaders, compile_stage, measured_program
from lens_probe import option, prepare_shaders, require, shader
from patch_read import inject
from vote_probe import holdout

ARMS = ('duo', 'ring', 'first', 'both')
DUO = '8aaaf7a27f7f4eaffc89ce30c2341a7ac88d43eafde8a530702eb3c44113d95b'
PACKET = '99c68f97f9b7004e780dc220328ca3aec8cbedd09786c2d73ca09bd04bba4615'
NOTES = {'fg-720': 'ba552873d44ca9fc9541f9a3bd948159fd19a24d',
         'fg-1080': '7e71c31f8e3dc20d646412dc92c0c80a4c18a4c6'}
FILES = {
    'strike-first.patch': '8366c26388d29b95a8fd51a5ada2d555fdece05bf88db7e1f4a62541bfd5fe8a',
    'strike-ring.patch': '445e5f2be56a6b6622c179d25f77642b17a855838bc76bd727c26518c79c665d',
    'strike-modules.json': 'bc688913a46dd8a14aaa5036b40be80559deaf2d1b6526823c4f3a81000867fb',
    'patch_read.py': '987fda0b8b72d99efea2580416d422f685a8e99690ad2d65830ab943e6830837',
    'strike.sha256': PACKET,
}


def receipt():
    camera.receipt()
    for name, digest in FILES.items():
        require(build.digest(HERE / name) == digest, 'source or shader receipt ' + name)
    return json.loads((HERE / 'strike-modules.json').read_text())


def duo_tree(joined, out):
    receipt()
    whole, duo = out / 'whole', out / 'duo'
    option(joined, whole, 'whole')
    require(build.tree_digest(whole) == camera.WHOLE_TREE, 'changed integer-center control')
    shutil.copytree(whole, duo)
    subprocess.run(['git', 'apply', '--no-index', camera.HERE / 'lens-duo.patch'], cwd=duo, check=True)
    compile_stage(duo, 'df_cam', 'df_cam', ['ZFG_DF_CLIST_COUNT'])
    require(build.tree_digest(duo) == DUO, 'changed camera control')
    return duo


def table(duo, out, target):
    expected = receipt()
    require(build.tree_digest(duo) == DUO and duo == out / 'duo', 'duo control')
    codes, lines = [], []
    for arm in ARMS:
        tree = out / arm
        if arm != 'duo':
            shutil.copytree(out / 'ring' if arm == 'both' else duo, tree)
            patch = HERE / ('strike-ring.patch' if arm == 'ring' else 'strike-first.patch')
            subprocess.run(['git', 'apply', '--no-index', patch], cwd=tree, check=True)
        compile_stage(tree, 'df_patch_q8', 'df_patch_q', ['ZFG_DF_LANES=8'])
        path = shader(tree, 'df_patch_q8')
        binary = build.binary(path.read_bytes())
        require(hashlib.sha256(binary).hexdigest() == expected[arm], arm + ' patch')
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
    hashes = dict(line.split()[::-1] for line in (HERE / 'strike.sha256').read_text().splitlines())
    strip = ndk / 'toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip'
    with tempfile.TemporaryDirectory() as tmp:
        for name in NOTES:
            path = Path(tmp) / name
            subprocess.run([strip, '--strip-all', out / 'replay' / name, '-o', path], check=True)
            print(name, build.digest(path), measured_program(name, path.read_bytes(), hashes[name], NOTES))


def replay(joined, dd, out, mode='audit', ndk=None):
    require(not any(out.is_relative_to(p) for p in (joined, dd, HERE.parent.parent)), 'isolated build')
    require(not ndk or mode == 'audit', 'Android packet uses synthetic pairs')
    kit = out / 'kit'
    kit.mkdir(parents=True)
    duo = duo_tree(joined, out)
    modules = prepare_shaders(duo, out, kit, not ndk, table=table)
    main, trials = kit / 'kit.cc', kit / 'trials.h'
    text = change(trials.read_text(), 'const auto required=(!transfer&&!packed)?42u:21u;', 'const auto required=1u;')
    text = holdout(text, kit) if mode == 'real' else change(text, '#if KIT_HEIGHT==720', '#if 0', 3)
    if mode == 'edge':
        text = change(text, 'MUST((stages[i]&required)==required);', 'MUST(stages[i]==(compat?0u:required));')
        main.write_text(change(main.read_text(), 'H=KIT_HEIGHT,W=H*16/9',
                               'H=KIT_HEIGHT==720?80:67,W=KIT_HEIGHT==720?66:97'))
        i = text.index('    load();')
        text = text[:i] + (HERE.parent / 'halo-edges.h').read_text() + text[text.index('#endif', i):]
    trials.write_text(text)
    if not ndk:
        inject(kit, duo)
    compile_shaders(duo, dd, out, kit, ndk)
    for h in (720, 1080):
        program = (out / f'replay/fg-{h}').read_bytes()
        require(all(code in program for code in modules), 'missing linked shader')
    if ndk:
        android(out, ndk)
        require(build.tree_digest(duo) == DUO, 'changed camera control')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('joined', 'dd', 'out'):
        parser.add_argument(key, type=lambda p: Path(p).resolve())
    parser.add_argument('--mode', choices=('edge', 'audit', 'real'), default='audit')
    parser.add_argument('--ndk', type=lambda p: Path(p).resolve())
    args = parser.parse_args()
    replay(args.joined, args.dd, args.out, args.mode, args.ndk)
