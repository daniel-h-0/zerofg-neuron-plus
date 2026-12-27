#!/usr/bin/env python3
"""Validate the exported GPU shader set and reproduce every changed module."""

import argparse
import json
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile


def binary(header):
    words = re.findall(rb'\b0x([0-9a-fA-F]{8})u\b', header)
    if len(words) < 5 or int(words[0], 16) != 0x07230203:
        raise ValueError('Expected a SPIR-V module')
    return struct.pack(f'<{len(words)}I', *(int(w, 16) for w in words))


def validate(path):
    subprocess.run([os.environ.get('ZEROFG_SPIRV_VAL', 'spirv-val'),
                    '--target-env', 'vulkan1.3', path], check=True)


def check_jump(module):
    # THIS_SIDE is known when RC7 creates each pipeline. Check the shape
    # of both variants without pretending to compile for a vendor GPU.
    for side in (0, 1):
        path = module.with_suffix(f'.{side}.spv')
        subprocess.run([os.environ.get('ZEROFG_SPIRV_OPT', 'spirv-opt'),
                        '--set-spec-const-default-value', f'0:{side}',
                        '--freeze-spec-const', '--fold-spec-const-op-composite',
                        '-O', module, '-o', path], check=True)
        validate(path)
        ops = subprocess.check_output([os.environ.get('ZEROFG_SPIRV_DIS', 'spirv-dis'), path])
        if b'OpLoopMerge' in ops or b'OpPhi' in ops:
            raise ValueError(f'Unexpected loop or phi in the label shader for side {side}')
        print(f'RC7 jump side {side} passed')


def recipes(layer_repair=False):
    if layer_repair:
        yield 'df_flat', 'df_flat', []
        for target in ('', '_rgba8'):
            flags = ['ZFG_DF_IMAGE_OUT'] + (['ZFG_DF_RGBA8'] if target else [])
            yield 'df_paint' + target, 'df_paint', [*flags, 'ZFG_PHASE']
    for name in ('df_cam', 'df_cut'):
        yield name, name, ['ZFG_DF_CLIST_COUNT']
    for name in ('rc7_seed', 'rc7_jump'):
        yield name, name, ['ZFG_RC7_CORE']
    # The shared source selects the direct and packed guide paths.
    for phase in ('', '_phase'):
        for target in ('', '_rgba8'):
            defines = ['ZFG_DF_IMAGE_OUT']
            if target:
                defines.append('ZFG_DF_RGBA8')
            if phase:
                defines.append('ZFG_PHASE')
            yield 'df_final' + phase + target, 'df_final', [*defines, 'ZFG_DF_CLIST_COUNT']


def verify_linked(layer_root, linked, fast_control=None):
    """Detect a stale build directory or a dropped prebuilt stage after linking."""
    ordinary = {name for name, _, _ in recipes()}
    for path, repair in ((linked, True), (fast_control, False)):
        if path is None:
            continue
        data = path.read_bytes()
        for name, _, _ in recipes(True):
            module = binary((layer_root / 'shaders/prebuilt/rc3' / (name + '.h')).read_bytes())
            copies = data.count(module)
            expected = int(repair or name in ordinary)
            if copies != expected:
                raise ValueError(f'{path} contains {copies} copies of {name}, expected {expected}')


def check(root, *, layer_repair=False):
    from export_zerofg import layer_recipe, verify_tree
    pin = json.loads(Path(__file__).with_name('zerofg.json').read_text())
    verify_tree(root, pin, patched=True, layer_repair=layer_repair)
    files = pin['inputs'] | pin['baseShaders']
    if layer_repair:
        files.update(layer_recipe()['files'])
    headers = [root / key for key in files
               if key.startswith('shaders/prebuilt/rc3/') and key.endswith('.h')]
    with tempfile.TemporaryDirectory() as temp:
        folder = Path(temp)
        for header in headers:
            module = folder / (header.stem + '.spv')
            module.write_bytes(binary(header.read_bytes()))
            validate(module)
        print(f'Validated {len(headers)} prebuilt Vulkan 1.3 modules')
        for name, stem, defines in recipes(layer_repair):
            stage = stem.split('_')[0]
            source = root / 'shaders' / stage / (stem + '.comp')
            header = folder / (name + '.h')
            subprocess.run([sys.executable, root / 'tools/compile_vulkan13_shader.py',
                            source, header, f'zerofg_{name}_spv',
                            *(f'-D{flag}=1' for flag in defines)], check=True)
            if header.read_bytes() != (root / 'shaders/prebuilt/rc3' / header.name).read_bytes():
                raise ValueError(f'Rebuilt {name} differs from the reviewed header')
            print(f'Rebuilt {name} byte for byte')
        check_jump(folder / 'rc7_jump.spv')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('export', type=Path)
    parser.add_argument('--layer-repair', action='store_true', help='require the opt-in layer repair export')
    parser.add_argument('--linked', type=Path, help='check the linked layer repair renderer or probe')
    parser.add_argument('--fast-control', type=Path, help='also check a separate fast build for comparison')
    args = parser.parse_args()
    if args.linked and not args.layer_repair:
        parser.error('--linked needs --layer-repair and the optional export')
    if args.fast_control and not args.linked:
        parser.error('--fast-control needs --linked')
    root = args.export.resolve(strict=True)
    check(root, layer_repair=args.layer_repair)
    if args.linked:
        verify_linked(root, args.linked, args.fast_control)
        print('Linked GPU shader set passed')
