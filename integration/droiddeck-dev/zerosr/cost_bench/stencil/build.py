"""Build a separate pair of ReallyZero archives in a new lab directory."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

from packet import receipt

HERE = Path(__file__).resolve().parent
GPU = HERE.parents[1] / 'app/gpu'
sys.path.insert(0, str(GPU))
from check_gpu_shaders import binary, recipes
from export_zerofg import layer_recipe, tree_digest, verify_tree

STUDY = 'e1c31b1041c75ae51d4b908ee948a801063f20e5e5241c3336567a9b1a9fea73'
FILTERED = 'abc458bdc740797ec3bb7d160a4df7430ec00345904f77b83588e3391f42b619'
FAST = '5a9bfdf55f3f0561e65081ef211ec20a201b9e23b49be84d76a6444819a4f97c'
LAYER = '5cdcb2e874ebf76acfe5c26e5ae1dde1ebcd2d5d4b533db49b29ec9c699063cd'
SOURCES = {
    'df_flat': 'e25afbae32886fae336c4005b5982952468235e45d3259a57a7a881115b5f24b',
    'df_paint': '3258352d93549b806459750caea033e0ff4f7058a4ac1dbc916ce1e2a2bf6d46',
}
EXTRA = {'df_flat', 'df_paint', 'df_paint_rgba8'}


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def check_sources(fast, layer):
    receipt()
    recipe = layer_recipe()
    pin = json.loads((GPU / 'zerofg.json').read_text())
    if (recipe['before'] != FAST or recipe['after'] != LAYER or
            tree_digest(fast) != FAST or tree_digest(layer) != LAYER):
        raise ValueError('Use the measured fresh ordinary and layer-repair exports')
    verify_tree(fast, pin, patched=True)
    verify_tree(layer, pin, patched=True, layer_repair=True)
    for stem, fingerprint in SOURCES.items():
        if digest(HERE / (stem + '.comp')) != fingerprint:
            raise ValueError('Modified stencil source ' + stem)


def check_filtered_inputs():
    pins = {
        'timing.h': 'b4cb5596716dcdbff8b934038f8c2c82d2231b1bf27a933c5b4ee74b3f8a46c5',
        'vertical.patch': '42b620db24e149dc62a3284977b030bce553b3112164a76be5a003006e2d9ab1',
        'filters.h': '64e7f3e36a83f0663a3e38604874b6d4cb4814fd140770d42a11a560d394193b',
        'payload.sha256': 'd5d0d3be83b01b563e95d2ca79efeadce177fbbe2c1e0012f8e32742f1d36fb0',
    }
    for name, expected in pins.items():
        if digest(HERE / 'filtered' / name) != expected:
            raise ValueError('Unexpected filtered replay input ' + name)


def replace_shaders(root, filtered=False):
    for stem in SOURCES:
        shutil.copyfile(HERE / (stem + '.comp'), root / 'shaders/df' / (stem + '.comp'))
    if filtered:
        check_filtered_inputs()
        subprocess.run(['git', 'apply', '--no-index', HERE / 'filtered/vertical.patch'],
                       cwd=root, check=True)
    for name, shader, defines in recipes(True):
        if name not in EXTRA:
            continue
        path = root / 'shaders/prebuilt/rc3' / (name + '.h')
        subprocess.run([sys.executable, '-B', 'tools/compile_vulkan13_shader.py',
                        f'shaders/df/{shader}.comp', path, 'zerofg_' + name + '_spv',
                        *['-D' + define for define in defines]], cwd=root, check=True)
        subprocess.run(['spirv-val', '--target-env', 'vulkan1.3', '-'],
                       input=binary(path.read_bytes()), check=True)
    if tree_digest(root) != (FILTERED if filtered else STUDY):
        raise ValueError('The resulting source or SPIR-V differs from the measured study')


def headers(fast, folder):
    # The same public ABI with two disjoint C++ namespaces in one process.
    folder.mkdir()
    for name in ('zerofg.h', 'backend_capabilities.h'):
        source = (fast / 'include/zerofg' / name).read_text()
        source = source.replace('namespace zerofg', 'namespace trial')
        source = source.replace('"zerofg/backend_capabilities.h"', '"trial/backend_capabilities.h"')
        (folder / name).write_text(source)


def check_linked(fast, layer, trial, exe):
    data = exe.read_bytes()
    for name, _, _ in recipes(True):
        header = Path('shaders/prebuilt/rc3') / (name + '.h')
        module = binary((trial / header).read_bytes())
        if name in EXTRA:
            old = binary((layer / header).read_bytes())
            if data.count(module) != 1 or old in data:
                raise ValueError('Missing or stale replacement ' + name)
        elif module not in data or (fast / header).read_bytes() != (trial / header).read_bytes():
            raise ValueError('Missing or changed ordinary stage ' + name)


def link_android(out, ndk, h, fast, kit, manifest):
    """Use the original standalone link order and ABI, then check the final ELF."""
    root = ndk / 'toolchains/llvm/prebuilt/linux-x86_64'
    replay = out / 'replay'
    driver, = (replay / f'CMakeFiles/fg-{h}.dir').rglob('driver.c.o')
    adreno = replay / 'adrenotools'
    exe = out / f'fg-{h}'
    command = [
        root / 'bin/clang++', '--target=aarch64-none-linux-android28', f'--sysroot={root}/sysroot',
        '-O3', '-std=c++20', '-fPIE', '-static-libstdc++', '-I' + str(out), f'-I{fast}/include',
        '-fdata-sections', '-ffunction-sections', '-fvisibility=hidden', '-fstack-protector-strong',
        '-D_FORTIFY_SOURCE=2', '-Wformat', '-Werror=format-security', '-Wl,--threads=1',
        '-Wl,--gc-sections', '-Wl,-z,max-page-size=16384', '-pie', '-Wl,-z,relro,-z,now',
        '-Wl,--exclude-libs,ALL', f'-DKIT_HEIGHT={h}', 'kit.cc', driver,
        out / 'plain/libzerofg.a', out / 'option/libzerofg.a', '-ldl', '-lm',
        adreno / 'libadrenotools.a', '-llog', '-landroid',
        adreno / 'lib/linkernsbypass/liblinkernsbypass.a', '-ldl', '-landroid', '-latomic',
        '-lm', '-lz', '-o', exe,
    ]
    subprocess.run(command, cwd=kit, check=True)
    subprocess.run([root / 'bin/llvm-strip', '--strip-unneeded', exe], check=True)
    hashes = dict(line.split()[::-1]
                  for line in manifest.read_text().splitlines())
    if digest(exe) != hashes[exe.name]:
        raise ValueError('Rebuilt ELF differs from the measured arm64 benchmark')
    return exe


def prepare_filtered_kit(output, host):
    """Use the same timed commands with independently filtered inputs."""
    output.mkdir()
    for name in ('scenes.h', 'main.h', 'compare.h'):
        shutil.copyfile(HERE / name, output / name)
    shutil.copyfile(HERE / 'filtered/filters.h', output / 'filters.h')
    source = (HERE / 'kit.cc').read_bytes()
    kit = source.replace(b'#include "scenes.h"', b'#include "filters.h"')
    if host:
        shutil.copyfile(HERE / 'filtered/timing.h', output / 'timing.h')
        wrapper = b'#define main replay_main\n#include "main.h"\n#undef main\n#include "timing.h"'
        kit = kit.replace(b'#include "main.h"', wrapper)
    (output / 'kit.cc').write_bytes(kit)
    return output


def compile_pair(fast, trial, dd, out, kit, ndk, definitions=(), replay_flags=()):
    """Build two isolated archives and their standalone test executable."""
    headers(fast, out / 'trial')
    common = ['-DCMAKE_BUILD_TYPE=Release']
    if ndk:
        common.extend([f'-DCMAKE_TOOLCHAIN_FILE={ndk}/build/cmake/android.toolchain.cmake',
                       '-DANDROID_ABI=arm64-v8a', '-DANDROID_PLATFORM=android-28',
                       '-DANDROID_STL=c++_static', '-DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON'])

    def compile_project(src, dst, flags):
        subprocess.run(['cmake', '-S', src, '-B', dst, *common, *flags], check=True)
        subprocess.run(['cmake', '--build', dst, '--parallel', os.getenv('THOR_JOBS', '1')],
                       check=True)

    options = ['-DZEROFG_PREBUILT_SHADERS=ON', '-DZEROFG_DF_DIRECT_RGBA8=ON']
    if not ndk:
        options.append('-DZEROFG_VULKAN_HEADERS_DIR:PATH=/usr/include')
    compile_project(fast, out / 'plain', options)
    flags = ' '.join(['-Dzerofg=trial', *definitions])
    compile_project(trial, out / 'option', [*options, '-DCMAKE_CXX_FLAGS=' + flags])
    compile_project(HERE, out / 'replay', [*replay_flags, f'-DSTENCIL_SOURCE={kit}', f'-DDD_DIR={dd}', f'-DFG_DIR={fast}',
                    f'-DTRIAL_HEADERS={out}', f'-DFAST_LIB={out}/plain/libzerofg.a',
                    f'-DTRIAL_LIB={out}/option/libzerofg.a'])


def build(fast, layer, dd, out, ndk=None, filtered=False):
    if any(out.is_relative_to(path) for path in (fast, layer, dd, HERE)):
        raise ValueError('Keep the standalone lab outside the input trees')
    check_sources(fast, layer)
    out.mkdir(parents=True, exist_ok=False)
    trial = out / 'study'
    shutil.copytree(layer, trial)
    replace_shaders(trial, filtered)
    kit = prepare_filtered_kit(out / 'filtered', not ndk) if filtered else HERE
    manifest = HERE / ('filtered/payload.sha256' if filtered else 'evidence/payload.sha256')
    compile_pair(fast, trial, dd, out, kit, ndk)
    check_sources(fast, layer)
    if filtered:
        check_filtered_inputs()
    if tree_digest(trial) != (FILTERED if filtered else STUDY):
        raise ValueError('Study changed during compilation')
    for h in (720, 1080):
        executable = link_android(out, ndk, h, fast, kit, manifest) if ndk else out / 'replay' / f'fg-{h}'
        check_linked(fast, layer, trial, executable)
        print(digest(executable), executable)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for field in ('fast', 'layer', 'dd', 'out'):
        parser.add_argument(field, type=Path)
    parser.add_argument('--ndk', type=Path)
    parser.add_argument('--filtered', action='store_true')
    args = parser.parse_args()
    build(args.fast.resolve(), args.layer.resolve(), args.dd.resolve(), args.out.resolve(),
          args.ndk.resolve() if args.ndk else None, args.filtered)
