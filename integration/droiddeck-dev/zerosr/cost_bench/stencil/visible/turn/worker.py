"""Build paired 1080p adapter replays from the qualified static engines. Offline only."""
import argparse
import gzip
import hashlib
import os
from pathlib import Path
import shutil
import struct
import subprocess

from device_build import HERE, change, harness, require

WRAPPER = {'cpp': '3afb33070794261fd626ac6c08f61f50e18c2262452f891a7d3cab05d4788137',
           'h': '2f882e259c849d57c3d3438559047c28787c216f62e511284fc3af6b45f0fb97'}
INPUT = '725c866461b31a1d0228ca46b9a9f1772b1e8f4a213db16b31216abecc7dbbc3'


def clips(packet, destination):
    require(hashlib.sha256(packet.read_bytes()).hexdigest() == INPUT, '1080p packet')
    size = 1920 * 1080 * 4
    with gzip.open(packet, 'rb') as stream, gzip.GzipFile(str(destination), 'wb', 2, mtime=0) as target:
        for key, gap in enumerate([2, 4, 4]):
            require(struct.unpack('<III', stream.read(12)) == (key, gap, 1), 'pair order')
            if key:
                pair = stream.read(5 * size)
                require(len(pair) == 5 * size, 'short pair')
                target.write(pair)
            else:
                stream.read(2 * size)
                stream.read((gap - 1) * size)


def assemble(out, dd):
    for ext, pin in WRAPPER.items():
        source = dd / ('app/src/main/cpp/waylandcomp/src/framegen_zerofg.' + ext)
        require(hashlib.sha256(source.read_bytes()).hexdigest() == pin, 'adapter revision')
    kit = out / 'kit'
    harness(kit)
    src = (kit / 'kit.cc').read_text().split('struct Output {', 1)[0]
    src = change(src, '#include "control_error.cpp"', '#include <thread>\n#include "control_error.cpp"')
    src = change(src, '#include "zerofg/zerofg.h"', '#include "zerofg/zerofg.h"\n#include "framegen_zerofg.h"')
    src = change(src, 'if(i<2 || transfer)a.usage', 'a.usage')
    src = change(src, 'else a.usage', 'if(i>=2)a.usage')
    main = (kit / 'compare.h').read_text()
    (kit / 'kit.cc').write_text(src + '#include "worker.h"\n' + main[main.index('int main('):])
    shutil.copyfile(HERE / 'worker.h', kit / 'worker.h')
    template = (HERE.parents[1] / 'CMakeLists.txt').read_text()
    root = HERE.parents[3] / 'app/gpu'
    template = change(template, 'set(root "\x24{CMAKE_CURRENT_SOURCE_DIR}/../../app/gpu")', f'set(root "{root}")')
    template = change(template, 'set(heights 720 1080)', 'set(heights 1080)')
    template = change(template, '"\x24{root}/driver.c")',
                      '"\x24{root}/driver.c" "\x24{cpp}/waylandcomp/src/framegen_zerofg.cpp")')
    template = change(template, 'PRIVATE KIT_HEIGHT=', 'PRIVATE DD_ZERO_REPLAY=1 KIT_HEIGHT=')
    (kit / 'CMakeLists.txt').write_text(template)
    return kit


def build(dd, paired, packet, out, ndk):
    require(not any(out.is_relative_to(x) for x in (dd, paired, HERE.parents[1])), 'fresh external output')
    out.mkdir()
    kit = assemble(out, dd)
    clips(packet, out / 'clip-1080.gz')
    link(dd, paired, kit, out, ndk)


def link(dd, paired, kit, out, ndk, *, recipes=None):
    flags = ['-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release', f'-DDD_DIR={dd}', f'-DFG_DIR={paired / "trial"}']
    if ndk:
        flags += [f'-DCMAKE_TOOLCHAIN_FILE={ndk}/build/cmake/android.toolchain.cmake',
                  '-DANDROID_ABI=arm64-v8a', '-DANDROID_PLATFORM=android-28',
                  '-DANDROID_STL=c++_static', '-DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON']
    if recipes is None:
        recipes = {arm: (arm, []) for arm in ('current', 'arc')}
    for arm, (engine, options) in recipes.items():
        folder = out / arm
        lib = paired / engine / 'plain/libzerofg.a'
        subprocess.run(['cmake', '-S', kit, '-B', folder, *flags, *options, f'-DFAST_LIB={lib}'], check=True)
        subprocess.run(['cmake', '--build', folder, '--parallel', os.getenv('THOR_JOBS', '1')], check=True)
        exe = out / f'{arm}-1080'
        shutil.copy2(folder / 'fg-1080', exe)
        if ndk:
            subprocess.run([ndk / 'toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip', exe], check=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('dd', 'paired', 'packet', 'out'):
        parser.add_argument(name, type=Path)
    parser.add_argument('--ndk', type=Path)
    args = parser.parse_args()
    build(args.dd.resolve(), args.paired.resolve(), args.packet.resolve(), args.out.resolve(), args.ndk)
