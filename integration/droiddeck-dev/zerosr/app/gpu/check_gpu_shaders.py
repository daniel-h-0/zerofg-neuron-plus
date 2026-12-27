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


def recipes():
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


def check(root):
    from export_zerofg import verify_tree
    pin = json.loads(Path(__file__).with_name('zerofg.json').read_text())
    verify_tree(root, pin, patched=True)
    headers = [root / key for key in pin['inputs'] | pin['baseShaders']
               if key.startswith('shaders/prebuilt/rc3/') and key.endswith('.h')]
    with tempfile.TemporaryDirectory() as temp:
        folder = Path(temp)
        for header in headers:
            module = folder / (header.stem + '.spv')
            module.write_bytes(binary(header.read_bytes()))
            validate(module)
        print(f'Validated {len(headers)} prebuilt Vulkan 1.3 modules')
        for name, stem, defines in recipes():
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
    check(parser.parse_args().export.resolve(strict=True))
