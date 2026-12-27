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
import zipfile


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


def check_payload(apk, modules, *, repair):
    """Check the two optimized arm64 products without extracting or executing them."""
    renderer = 'lib/arm64-v8a/libdroiddeckwayland.so'
    probe = 'lib/arm64-v8a/libzerogpucheck.so'
    # DfContext selects the eight-lane specialization for quad search.
    # The probe also dead-strips the three compositor-only HUD stages.
    unused = {'df_patch_q'}
    if not repair:
        unused.update(('df_flat', 'df_paint', 'df_paint_rgba8'))
    with zipfile.ZipFile(apk) as archive:
        for path in (renderer, probe):
            if archive.namelist().count(path) != 1:
                raise ValueError(f'{apk} needs exactly one {path}')
            info = archive.getinfo(path)
            if not 64 <= info.file_size <= 64 * 1024 * 1024:
                raise ValueError(f'{apk} unexpected library size for {path}')
            data = archive.read(info)
            if data[:7] != b'\x7fELF\x02\x01\x01' or struct.unpack_from('<HH', data, 16) != (3, 183):
                raise ValueError(f'{apk} expected an arm64 shared object or PIE for {path}')
            count = 0
            for name, module in modules.items():
                copies = data.count(module)
                hud = name in ('hud_compose', 'hud_occupancy', 'hud_prep')
                expected = int(name not in unused and (path != probe or not hud))
                if copies != expected:
                    raise ValueError(f'{apk} {path} contains {copies} copies of {name}, expected {expected}')
                count += copies
            print(f'{apk.name} {path} matched {count} GPU stages')


def verify_packages(layer_root, fast, layer):
    """Use the checked optional headers to test both presence and absence."""
    from export_zerofg import layer_recipe
    pin = json.loads(Path(__file__).with_name('zerofg.json').read_text())
    files = pin['inputs'] | pin['baseShaders'] | layer_recipe()['files']
    modules = {Path(name).stem: binary((layer_root / name).read_bytes())
               for name in files if name.startswith('shaders/prebuilt/rc3/') and name.endswith('.h')}
    if len(modules) != 71 or len(set(modules.values())) != len(modules):
        raise ValueError('Expected 71 distinct linked-stage candidates')
    for paths, repair in ((fast, False), (layer, True)):
        for apk in paths:
            check_payload(apk, modules, repair=repair)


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
    parser.add_argument('--fast-apk', action='append', type=Path, default=[],
                        help='check the ordinary arm64 renderer and GPU probe inside a final APK')
    parser.add_argument('--layer-apk', action='append', type=Path, default=[],
                        help='require both packaged libraries to include the optional repair')
    args = parser.parse_args()
    if args.linked and not args.layer_repair:
        parser.error('--linked needs --layer-repair and the optional export')
    if args.fast_control and not args.linked:
        parser.error('--fast-control needs --linked')
    if (args.fast_apk or args.layer_apk) and not args.layer_repair:
        parser.error('APK checks need --layer-repair and the optional export as a reference for both builds')
    root = args.export.resolve(strict=True)
    check(root, layer_repair=args.layer_repair)
    if args.linked:
        verify_linked(root, args.linked, args.fast_control)
        print('Linked GPU shader set passed')
    if args.fast_apk or args.layer_apk:
        verify_packages(root, args.fast_apk, args.layer_apk)
