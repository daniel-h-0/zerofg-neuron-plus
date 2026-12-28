"""Build a private software renderer with interchangeable visible-side policies."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import sys
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / 'dispatch'))
from dispatch_option import build, compile_stage, require, shader, stages
from joined import TREE, inputs
from rebuild import change, compile_shaders, prepare_shaders

ARMS = ('control', 'clip', 'echo', 'flat', 'cap', 'detail')
COST = ('joined', 'detail', 'whole', 'both')
PACKET = 'a44a292c5415aa3103a713787726e617cef2ed390635790ce7f2ce6976372b06'
EDGE = '24de6c6642595704c00b6704e6b8b69c71a676d5762df2fb152dee2ac477130d'
NOTES = {'fg-720': '3077662a116d2541f067948e58e17ff473a0241c',
         'fg-1080': '0ae3157c4c5c76e940f59dafd3b6f33a32f4e617'}


def modules(tree, folder, arm):
    from vote_probe import option
    require(arm in (*ARMS, *COST) and build.tree_digest(tree) == TREE, 'use the joined lab tree')
    require(not folder.is_relative_to(tree) and not folder.is_relative_to(HERE.parent), 'external scratch')
    if arm in ('joined', 'whole'):
        return option(tree, folder, arm)
    source = folder.parent / 'whole' if arm == 'both' else tree
    shutil.copytree(source, folder)
    if arm != 'control':
        dest = folder / 'shaders/df/df_final.comp'
        extra = ', cb' if arm == 'both' else ''
        anchor = '        cb = real_sharp5(1, pb.x, pb.y' + extra + ');\n      }'
        mode = ARMS.index('detail' if arm == 'both' else arm)
        block = f'#define RIM_MODE {mode}\n' + (HERE / 'visible.glsl').read_text()
        dest.write_text(change(dest.read_text(), anchor, anchor[:-7] + block + '      }'))
    result = {}
    for name, source, flags in stages():
        if source != 'df_final':
            continue
        compile_stage(folder, name, source, flags)
        header = shader(folder, name)
        data = build.binary(header.read_bytes())
        require((data == build.binary(shader(tree, name).read_bytes())) == (arm == 'control'), name)
        result[name] = (header, data)
    return result


def table(tree, folder, output, arms=ARMS, *, compile_arm=modules, receipt_file=None):
    lines, codes, receipt = [], [], {}
    for arm in arms:
        entries = []
        receipt[arm] = {}
        for name, (path, binary) in compile_arm(tree, folder / arm, arm).items():
            codes.append(binary)
            receipt[arm][name] = hashlib.sha256(binary).hexdigest()
            key = arm + '_' + name
            lines.append('static const uint32_t ' + key + '[] = ' + path.read_text().split('[] = ', 1)[1])
            entries.append('{' + key + ',sizeof ' + key + '}')
        lines.append('static const Module table_' + arm + '[] = {' + ','.join(entries) + '};\n')
    lines.append('static const Module* const variants[] = {' + ','.join('table_' + k for k in arms) + '};\n')
    lines.append('static const char* const labels[] = {' + ''.join('"' + k + '",' for k in arms) + '};\n')
    lines.append(f'constexpr int count = {len(arms)};\nconstexpr int nstages = 4;\n')
    require(len(set(codes)) == len(arms) * 4, 'unique modules')
    output.write_text(''.join(lines))
    if receipt_file is not None:
        expect, pin = receipt_file
    elif arms == COST:
        expect, pin = HERE / 'edge-modules.json', EDGE
    else:
        expect = HERE / 'modules.json'
        pin = 'e4653fb9596f5b3ac9e153d595f4395a9425b24107717dcfc836f4d67360daef'
    require(build.digest(expect) == pin, 'module receipt')
    reference = json.loads(expect.read_text())
    require(receipt == {k: reference[k] for k in arms}, 'shader modules')
    return codes


def android(output, ndk, *, manifest=HERE / 'edge.sha256', packet=PACKET, notes=NOTES):
    from check_startup import measured_program
    require(build.digest(manifest) == packet, 'packet manifest')
    hashes = dict(line.split()[::-1] for line in manifest.read_text().splitlines())
    strip = ndk / 'toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip'
    with tempfile.TemporaryDirectory() as tmp:
        for name in notes:
            path = Path(tmp) / name
            subprocess.run([strip, '--strip-unneeded', output / 'replay' / name, '-o', path], check=True)
            print(name, build.digest(path), measured_program(name, path.read_bytes(), hashes[name], notes))


def replay(tree, dd, output, cost=False, ndk=None):
    inputs()
    require(not any(output.is_relative_to(p) for p in (tree, dd, HERE.parent)), 'isolated build')
    kit = output / 'kit'
    kit.mkdir(parents=True)
    require(cost or not ndk, 'the interactive stream is host only')
    arms = COST if cost else ARMS
    data = prepare_shaders(tree, output, kit, not ndk, table=lambda *args: table(*args, arms=arms))
    if cost:
        from subset import IDS
        packet = kit / 'packets.h'
        packet.write_text(change(packet.read_text(), 'clip_count=20', f'clip_count={len(IDS)}'))
        shutil.copyfile(HERE / 'edge-cost.h', kit / 'trials.h')
    else:
        main = kit / 'kit.cc'
        main.write_text(change(main.read_text(), '#include "trials.h"', '#include "stream.h"'))
        shutil.copyfile(HERE / 'stream.h', kit / 'stream.h')
    compile_shaders(tree, dd, output, kit, ndk)
    if ndk:
        android(output, ndk)
    for height in (720, 1080):
        linked = (output / f'replay/fg-{height}').read_bytes()
        require(all(code in linked for code in data), 'missing module')
    require(build.tree_digest(tree) == TREE, 'joined export changed')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('joined', 'dd', 'output'):
        parser.add_argument(key, type=lambda p: Path(p).resolve())
    parser.add_argument('--cost', action='store_true', help='replay both integer-center controls and detail')
    parser.add_argument('--ndk', type=Path)
    args = parser.parse_args()
    replay(args.joined, args.dd, args.output, args.cost, args.ndk)
