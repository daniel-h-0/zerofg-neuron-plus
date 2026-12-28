"""Rebuild the paired camera holdout and measure the extra cost of GPU timestamps."""
import argparse
import hashlib
from pathlib import Path
import shutil
import subprocess
import tempfile

from lens_probe import HERE, WHOLE_TREE, build, change, compile_shaders, compile_stage, inject, measured_program
from lens_probe import option, prepare_shaders, receipt, require, shader
from scope_stamp import instrument
from vote_probe import holdout

PAIR = ('whole', 'duo')
ARMS = (*PAIR, 'trace', 'clock')
PACKET = '33d79b56bc1103deefa17912b6f2cddbecf46d079f712aea9ead820006a6a068'
NOTES = {'fg-720': 'b8ba51e17207a126d71c8e37827a6bc79f1653cc',
         'fg-1080': '496fcc4d49045a73f6f3f1b513a396a429833e07'}
FILES = {'scope_stamp.py': '2adbbeeeefb130eab39ca77e7e7e32e4de68f0da3b672a3507b4bfc2290cc806',
         'timestamps.h': '361906afd17c6dda4d592f65a47173cac7c316572f5319b4ec6a4f322a8a1ae4',
         'scope.sha256': PACKET}


def verify():
    for name, expected in FILES.items():
        require(build.digest(HERE / name) == expected, name)
    return receipt()


def table(whole, out, target, read):
    expected = verify()
    require(build.tree_digest(whole) == WHOLE_TREE and whole == out / 'whole', 'whole control')
    codes, lines = [], []
    for arm in PAIR:
        tree = out / arm
        if arm != 'whole':
            shutil.copytree(whole, tree)
            subprocess.run(['git', 'apply', '--no-index', HERE / 'lens-duo.patch'], cwd=tree, check=True)
            compile_stage(tree, 'df_cam', 'df_cam', ['ZFG_DF_CLIST_COUNT'])
        path = shader(tree, 'df_cam')
        binary = build.binary(path.read_bytes())
        require(hashlib.sha256(binary).hexdigest() == expected[arm], arm + ' camera')
        codes.append(binary)
        lines.append('static const uint32_t variant_' + arm + '[] = ' + path.read_text().split('[] = ', 1)[1])
        lines.append('static const Module table_' + arm + '[] = {{variant_' + arm + ',sizeof variant_' + arm + '}};\n')
    arms = PAIR if read else ARMS
    tables = ','.join('table_' + PAIR[i % 2] for i in range(len(arms)))
    lines.append('static const Module* const variants[] = {' + tables + '};\n')
    lines.append('static const char* const labels[] = {' + ''.join('"' + k + '",' for k in arms) + '};\n')
    lines.append(f'constexpr int count = {len(arms)};\nconstexpr int nstages = 1;\n')
    target.write_text(''.join(lines))
    return codes


def android(out, ndk):
    hashes = dict(line.split()[::-1] for line in (HERE / 'scope.sha256').read_text().splitlines())
    strip = ndk / 'toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip'
    with tempfile.TemporaryDirectory() as tmp:
        for name in NOTES:
            path = Path(tmp) / name
            subprocess.run([strip, '--strip-unneeded', out / 'replay' / name, '-o', path], check=True)
            print(name, build.digest(path), measured_program(name, path.read_bytes(), hashes[name], NOTES))


def replay(joined, dd, out, ndk=None, read=False):
    require(not any(out.is_relative_to(p) for p in (joined, dd, HERE.parent.parent)), 'isolated build')
    require(not ndk or not read, 'readback is host-only')
    kit = out / 'kit'
    kit.mkdir(parents=True)
    whole = out / 'whole'
    option(joined, whole, 'whole')
    modules = prepare_shaders(whole, out, kit, not ndk, table=lambda *args: table(*args, read))
    trials = kit / 'trials.h'
    text = change(trials.read_text(), 'const auto required=(!transfer&&!packed)?42u:21u;', 'const auto required=1u;')
    if read:
        text = change(text, '+round/2+count', '+count')
    trials.write_text(holdout(text, kit))
    if read:
        inject(kit)
    else:
        instrument(kit, whole)
    compile_shaders(whole, dd, out, kit, ndk)
    for h in (720, 1080):
        program = (out / f'replay/fg-{h}').read_bytes()
        require(all(code in program for code in modules), 'missing linked shader')
    if ndk:
        android(out, ndk)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('joined', 'dd', 'output'):
        parser.add_argument(key, type=lambda p: Path(p).resolve())
    parser.add_argument('--ndk', type=Path)
    parser.add_argument('--read', action='store_true')
    args = parser.parse_args()
    replay(args.joined, args.dd, args.output, args.ndk, args.read)
