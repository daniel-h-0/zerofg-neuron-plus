"""Build an isolated placement study using the measured ordinary export."""

import argparse
import json
import shutil
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import build  # noqa: E402

STUDY = '813b22714687764ec21a5c9732e5bc0d6addce45a42288ca2174c1f36179c94d'
PINS = {
    'payload.sha256': 'febd6de44697a6ba58d938f02e01c4ede85d3f29fa8443c3ab91e868d2cd5597',
    'neighbors.patch': '19b225656d1ac6f81bfcf355e665d7c394ba41869ba397c5f3c00207dec5ad2e',
    'cases.h': 'f8287f1a0fd447ee453f020b1a5de8b89ab727c7e8ffe4d9cf7f8a40a0965cb4',
    'main.h': '0368489cbd8f95ab8e490718cc81407faa2f15ceaf147aba1ed26ec5dc22e8f6',
    'measure.h': '3b3db2ba69f9ac931accc2376d6f68d0031b53157d9cfb28a7a351e516ca0afc',
    'packets.h': '38a5f29506e400737937ed8b0d53b225ac6bc430aed0497f9ac4469b334824c9',
}
# Both C++ archives include global inline SPIR-V arrays. Renaming the C++
# namespace alone allows the linker to keep a shorter array for both uses.
# The two direct RGBA8 variants already have internal linkage.
DEFINITIONS = (
    '-Dzerofg_df_final_spv=trial_df_final_spv',
    '-Dzerofg_df_final_phase_spv=trial_df_final_phase_spv',
)


def verify_inputs():
    build.receipt()
    for name, expected in PINS.items():
        if build.digest(HERE / name) != expected:
            raise ValueError('Unexpected replay source ' + name)


def verify_export(fast):
    verify_inputs()
    if build.tree_digest(fast) != build.FAST:
        raise ValueError('Use the measured ordinary export')
    pin = json.loads((build.GPU / 'zerofg.json').read_text())
    build.verify_tree(fast, pin, patched=True)


def stages():
    return [r for r in build.recipes() if r[1] == 'df_final']


def prepare_kit(folder):
    folder.mkdir()
    for name in PINS:
        if name.endswith('.h'):
            shutil.copyfile(HERE / name, folder / name)
    source = (HERE.parent / 'kit.cc').read_bytes()
    source = source.replace(b'#include "scenes.h"', b'#include "packets.h"')
    source = source.replace(b'#include "compare.h"', b'#include "measure.h"\n#include "cases.h"')
    (folder / 'kit.cc').write_bytes(source)


def prepare_trial(fast, trial):
    shutil.copytree(fast, trial)
    subprocess.run(['git', 'apply', '--no-index', HERE / 'neighbors.patch'], cwd=trial, check=True)
    for name, source, defines in stages():
        header = f'shaders/prebuilt/rc3/{name}.h'
        subprocess.run(
            [
                sys.executable,
                '-B',
                'tools/compile_vulkan13_shader.py',
                f'shaders/df/{source}.comp',
                header,
                f'zerofg_{name}_spv',
                *['-D' + flag for flag in defines],
            ],
            cwd=trial,
            check=True,
        )
        subprocess.run(
            ['spirv-val', '--target-env', 'vulkan1.3', '-'],
            input=build.binary((trial / header).read_bytes()),
            check=True,
        )
    if build.tree_digest(trial) != STUDY:
        raise ValueError('Unexpected trial source or shader digest')


def verify_modules(data, modules):
    if len(modules) != 8 or len(set(modules)) != 8:
        raise ValueError('Expected eight disjoint modules')
    if any(data.count(entry) != 1 for entry in modules):
        raise ValueError('A linked final shader is missing or duplicated')


def linked(fast, trial, executable):
    modules = [
        build.binary((tree / f'shaders/prebuilt/rc3/{name}.h').read_bytes())
        for tree in (fast, trial)
        for name, _, _ in stages()
    ]
    verify_modules(executable.read_bytes(), modules)


def rebuild(fast, dd, out, ndk):
    if any(out.is_relative_to(root) for root in (fast, dd, HERE.parent)):
        raise ValueError('Use a new external lab directory')
    verify_export(fast)
    out.mkdir(parents=True, exist_ok=False)
    trial, kit = out / 'study', out / 'witness'
    prepare_trial(fast, trial)
    prepare_kit(kit)
    build.compile_pair(fast, trial, dd, out, kit, ndk, DEFINITIONS, ('-DSTENCIL_RECORDINGS=ON',))
    verify_export(fast)
    if build.tree_digest(trial) != STUDY:
        raise ValueError('The study tree changed during compilation')
    exe = (
        build.link_android(out, ndk, 720, fast, kit, HERE / 'payload.sha256')
        if ndk
        else out / 'replay/fg-720'
    )
    linked(fast, trial, exe)
    print(build.digest(exe), exe)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('fast', 'dd', 'out'):
        parser.add_argument(key, type=Path)
    parser.add_argument('--ndk', type=Path)
    args = parser.parse_args()
    rebuild(
        args.fast.resolve(),
        args.dd.resolve(),
        args.out.resolve(),
        args.ndk.resolve() if args.ndk else None,
    )
