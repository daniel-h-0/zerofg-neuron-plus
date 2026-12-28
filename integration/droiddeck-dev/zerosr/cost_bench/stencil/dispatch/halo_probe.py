"""Rebuild the halo bounds as independent lab options on the measured joined tree."""
import argparse
import hashlib
from pathlib import Path
import shutil
import subprocess
import tempfile

from cache_report import digest, require
from check_startup import measured_program
from dispatch_option import build, compile_stage, shader
from halo_report import ARMS, MANIFEST
from joined import TREE, inputs
from rebuild import change, compile_shaders, prepare_shaders

HERE = Path(__file__).resolve().parent
FILES = {
    'halo-quad.patch': '6f5615ed308fb7b89a8837dd1d6bb48c69ff9e7d942d7df7b12dee115a342421',
    'halo-skip.patch': 'a50b29dde632fa5c2415d3746fed9c4ad818c2d06ce8ffa7ac12b821543e0b5b',
    'halo-tight.patch': '1955b10964640581a46431f79319d3cc1909cdb9fc96d79261af1f9e6f89f87f',
    'halo-edges.h': 'aea74470b6f1965b8810047d0028b91d5762248b7fab4060be1c8a4f7fe92453',
}
MODULES = {
    'joined': '26845b50638abaca62ba54a20a566bc1588ca50f17dae28f4658676f4d1ecc2c',
    'quad': 'f26a116933fc57575f41fa33156f5ba7724609ea97cc321db564ce3b51853d76',
    'skip': '44714a8adb32643ed37447fd525fb12afdd81acd40628681d18c33e8eae24b21',
    'tight': '978854685603f4535ef47c962783abf21a65b402ac7ebd4ba60a5d1746d88a39',
}
NOTES = {'fg-720': '5aa839df96199f46f248b982ab3049045658cd56',
         'fg-1080': 'e71aafc5aebacdb00e16895f93f616fd4126e051'}


def verify():
    inputs()
    for name, sha in FILES.items():
        require(digest(HERE / name) == sha, 'source ' + name)
    manifest = HERE / 'halo.sha256'
    require(digest(manifest) == MANIFEST, 'packet')
    return dict(line.split()[::-1] for line in manifest.read_text().splitlines())


def option(tree, out, arm):
    verify()
    require(arm in ARMS, 'arm')
    require(not out.is_relative_to(tree) and not out.is_relative_to(HERE.parent), 'isolated work directory')
    require(build.tree_digest(tree) == TREE, 'use the joined lab export')
    shutil.copytree(tree, out)
    for step in ARMS[1:ARMS.index(arm)+1]:
        subprocess.run(['git', 'apply', '--no-index', HERE / ('halo-' + step + '.patch')], cwd=out, check=True)
    compile_stage(out, 'df_halo', 'df_halo', [])
    header = shader(out, 'df_halo')
    code = build.binary(header.read_bytes())
    require(hashlib.sha256(code).hexdigest() == MODULES[arm], 'SPIR-V ' + arm)
    require((code == build.binary(shader(tree, 'df_halo').read_bytes())) == (arm == 'joined'), 'control')
    return header, code


def table(tree, work, target):
    modules, lines = [], []
    for arm in ARMS:
        path, code = option(tree, work / arm, arm)
        modules.append(code)
        lines.append('static const uint32_t variant_' + arm + '[] = ' + path.read_text().split('[] = ', 1)[1])
        lines.append('static const Module table_' + arm + '[] = {{variant_' + arm + ',sizeof variant_' + arm + '}};\n')
    lines.append('static const Module* const variants[] = {' + ','.join('table_' + k for k in ARMS) + '};\n')
    lines.append('static const char* const labels[] = {' + ''.join('"' + k + '",' for k in ARMS) + '};\n')
    lines.append(f'constexpr int count = {len(ARMS)};\nconstexpr int nstages = 1;\n')
    target.write_text(''.join(lines))
    return modules


def prepare(tree, out, mode, ndk):
    require(not out.is_relative_to(tree) and not out.is_relative_to(HERE.parent), 'isolated work directory')
    require(not ndk or mode == 'synthetic', 'only the stencil cases were run on Android')
    out.mkdir(parents=True)
    kit = out / 'kit'
    kit.mkdir()
    modules = prepare_shaders(tree, out, kit, not ndk, table=table)
    template = kit / 'trials.h'
    text = change(template.read_text(), 'const auto required=(!transfer&&!packed)?42u:21u;', 'const auto required=1u;')
    if mode != 'real':
        text = change(text, '#if KIT_HEIGHT==720', '#if 0', 3)
    if mode == 'edge':
        main = kit / 'kit.cc'
        main.write_text(change(main.read_text(), 'H=KIT_HEIGHT,W=H*16/9',
                               'H=KIT_HEIGHT==720?80:67,W=KIT_HEIGHT==720?66:97'))
        start = text.index('    load();')
        text = text[:start] + (HERE / 'halo-edges.h').read_text() + text[text.index('#endif', start):]
    template.write_text(text)
    return kit, modules


def check(out, ndk):
    hashes = verify()
    strip = ndk / 'toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip'
    with tempfile.TemporaryDirectory() as tmp:
        for name in NOTES:
            path = Path(tmp) / name
            subprocess.run([strip, '--strip-unneeded', out / 'replay' / name, '-o', path], check=True)
            measured = measured_program(name, path.read_bytes(), hashes[name], NOTES)
            print(digest(path), name, measured)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest='verb', required=True)
    for name in ('option', 'build'):
        op = commands.add_parser(name)
        op.add_argument('tree', type=lambda p: Path(p).resolve())
        op.add_argument('output', type=lambda p: Path(p).resolve())
        if name == 'option':
            op.add_argument('arm', choices=ARMS)
        else:
            op.add_argument('dd', type=lambda p: Path(p).resolve())
            op.add_argument('--mode', choices=['real', 'edge', 'synthetic'], default='synthetic')
            op.add_argument('--ndk', type=lambda p: Path(p).resolve())
    args = parser.parse_args()
    if args.verb == 'option':
        option(args.tree, args.output, args.arm)
    else:
        source, binaries = prepare(args.tree, args.output, args.mode, args.ndk)
        compile_shaders(args.tree, args.dd, args.output, source, args.ndk)
        for h in (720, 1080):
            content = (args.output / f'replay/fg-{h}').read_bytes()
            require(all(code in content for code in binaries), 'linked modules')
        if args.ndk:
            check(args.output, args.ndk)
