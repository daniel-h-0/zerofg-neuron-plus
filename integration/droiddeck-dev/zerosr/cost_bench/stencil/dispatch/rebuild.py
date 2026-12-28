"""Rebuild the isolated command recording or shader comparison. No device access."""

import argparse
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import struct

from dispatch_option import HERE, OPTIONS, build, prepare, require, shader, stages, verify_export

PARENT = HERE.parent
TABLE = '24f9ccba9db1869d96b02bc4e8aa4c326de678b78cc4248720305ad05e625ea3'


# The NDK links with -g before stripping. Paths embedded in those debug
# sections alter the GNU build ID even when the entire stripped program
# is otherwise byte identical. Retain and print the actual file digest.
# Only the in-memory comparison here substitutes the original note value.
BUILD_IDS = {
    ('joined', 720): '0d088eacc0e050e4385e68d0f5aaa0d0a5452fa1',
    ('joined', 1080): 'ead0f3e8bc77c9c5cc4781b0d90200444bbe7bf2',
    ('shaders', 720): '02481bd75e57a9694abc2b55587e5ab40a3f7cca',
    ('shaders', 1080): '3e579f4d9aee6f377d640ec4cdd5faf6c11224ea',
    ('descriptor', 720): '4919336c419c5379779e7a99d3dbf9dbacc7db42',
    ('descriptor', 1080): 'c9bf92b91ac017a33e1cbcdbdf9e0090d4629f55',
}


def verify_elf(data, mode, height, expected):
    if hashlib.sha256(data).hexdigest() == expected:
        return 'exact ELF'
    # All four measured ELF files have exactly one such GNU note at 0x320.
    head = struct.pack('<III4s', 4, 20, 3, b'GNU\0')
    require(data[0x320:0x330] == head and data.count(head) == 1, 'GNU note')
    value = bytes.fromhex(BUILD_IDS[mode, height])
    candidate = data[:0x330] + value + data[0x344:]
    require(hashlib.sha256(candidate).hexdigest() == expected, 'stripped program')
    return 'identical except for GNU build ID'


def module_table(fast, out, target):
    """Intern each distinct module once. Each pipeline sees one selected table."""
    modules, names, lines = {}, [], []
    for arm in OPTIONS:
        if arm == 'descriptor':
            continue
        tree = out / arm
        prepare(fast, tree, arm)
        names.append(arm)
        entries = []
        for name, _, _ in stages():
            header = shader(tree, name)
            data = build.binary(header.read_bytes())
            if data not in modules:
                key = arm + '_' + name
                modules[data] = key
                lines.append('static const uint32_t ' + key + '[] = ' + header.read_text().split('[] = ', 1)[1])
            key = modules[data]
            entries.append('{' + key + ',sizeof ' + key + '}')
        lines.append('static const Module table_' + arm + '[] = {' + ','.join(entries) + '};\n')
    lines.append('static const Module* const variants[] = {' + ','.join('table_' + k for k in names) + '};\n')
    lines.append('static const char* const labels[] = {' + ''.join('"' + k + '",' for k in names) + '};\n')
    lines.append(f'constexpr int count = {len(names)};\nconstexpr int nstages = {len(tuple(stages()))};\n')
    target.write_text(''.join(lines))
    require(len(modules) == 18 and build.digest(target) == TABLE, 'shader table')
    return modules


def change(source, before, after, count=1):
    require(source.count(before) == count, 'common replay shell')
    return source.replace(before, after)


def prepare_shaders(fast, out, kit, host, *, table=module_table):
    modules = table(fast, out, kit / 'variants.h')
    for name in ('packets.h', 'scenes.h', 'switch.h', 'trials.h'):
        src = {'packets.h': PARENT / 'witness', 'scenes.h': PARENT}.get(name, HERE)
        shutil.copyfile(src / name, kit / name)
    if host:
        trials = kit / 'trials.h'
        trials.write_text(change(trials.read_text(), '!r.blits', 'r.blits==uint32_t(transfer?factor-1:0)'))
    src = (PARENT / 'kit.cc').read_text().split('Output run(trial::', 1)[0]
    src = change(src, '#include "trial/zerofg.h"\n', '')
    hook = 'VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL device_fn'
    src = change(src, hook, '#include "switch.h"\n' + hook)
    i = src.index('\n', src.index(hook)) + 1
    src = src[:i] + '    if(!std::strcmp(name,"vkCreateShaderModule"))return PFN_vkVoidFunction(create_shader);\n' + src[i:]
    (kit / 'kit.cc').write_text(src + '#include "trials.h"\n')
    return modules


def prepare_descriptor(fast, out, kit, host):
    prepare(fast, out / 'descriptor', 'descriptor')
    for name in ('desc-cases.h', 'submit.h'):
        shutil.copyfile(HERE / name, kit / name)
    shutil.copyfile(PARENT / 'scenes.h', kit / 'scenes.h')
    src = '#include <ctime>\n' + (PARENT / 'kit.cc').read_text()
    hook = 'VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL device_fn'
    src = change(src, hook, '#include "submit.h"\n' + hook)
    anchor = '    return vkGetDeviceProcAddr(d,name);'
    src = change(src, anchor, '''    if(!std::strcmp(name,"vkUpdateDescriptorSets")){
        underlying_updates=PFN_vkUpdateDescriptorSets(vkGetDeviceProcAddr(d,name));
        MUST(underlying_updates);
        return PFN_vkVoidFunction(observe_updates);
    }
''' + anchor)
    src = change(src, '    double ms=-1.0;', '    double ms=-1.0;\n    uint32_t call=0,updates=0;\n    uint64_t ns=0;')
    src = change(src, '    fills=blits=0;', '    fills=blits=updates=writes=0;\n    const auto start=clocks();', 2)
    src = change(src, '    result.fills=fills;',
                 '    result.ns=clocks()-start;result.call=updates;result.updates=writes;\n    result.fills=fills;', 2)
    (kit / 'kit.cc').write_text(change(src, '#include "compare.h"', '#include "desc-cases.h"'))
    main = (PARENT / 'main.h').read_text()
    main = change(main, 'const int rounds=4;', 'const int rounds=6;')
    if host:
        main = change(main, '    load();\n    open_gpu(', '''    transfer=std::getenv("GPU_TRANSFER");
    packed=std::getenv("GPU_PACKED");
    compat=std::getenv("GPU_COMPAT");
    load();
    open_gpu(''')
    (kit / 'main.h').write_text(main)


def compile_shaders(fast, dd, out, kit, ndk):
    flags = ['-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release']
    plain = ['-DZEROFG_PREBUILT_SHADERS=ON', '-DZEROFG_DF_DIRECT_RGBA8=ON']
    if ndk:
        flags.extend([f'-DCMAKE_TOOLCHAIN_FILE={ndk}/build/cmake/android.toolchain.cmake',
                      '-DANDROID_ABI=arm64-v8a', '-DANDROID_PLATFORM=android-28',
                      '-DANDROID_STL=c++_static', '-DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON'])
    else:
        plain.append('-DZEROFG_VULKAN_HEADERS_DIR:PATH=/usr/include')
    replay = [f'-DSTENCIL_SOURCE={kit}', f'-DDD_DIR={dd}', f'-DFG_DIR={fast}',
              f'-DFAST_LIB={out}/plain/libzerofg.a']
    for src, folder, options in ((fast, out / 'plain', plain), (PARENT, out / 'replay', replay)):
        subprocess.run(['cmake', '-S', src, '-B', folder, *flags, *options], check=True)
        subprocess.run(['cmake', '--build', folder, '--parallel', os.getenv('THOR_JOBS', '1')], check=True)


def rebuild(fast, dd, out, mode, ndk):
    require(not any(out.is_relative_to(p) for p in (fast, dd, PARENT)), 'use an external lab folder')
    verify_export(fast)
    out.mkdir(parents=True)
    kit = out / 'kit'
    kit.mkdir()
    modules = {}
    if mode == 'shaders':
        modules = prepare_shaders(fast, out, kit, not ndk)
        compile_shaders(fast, dd, out, kit, ndk)
    else:
        prepare_descriptor(fast, out, kit, not ndk)
        build.compile_pair(fast, out / 'descriptor', dd, out, kit, ndk)
    verify_export(fast)
    payload = dict(line.split()[::-1] for line in (HERE / (mode + '.sha256')).read_text().splitlines())
    for h in (720, 1080):
        exe = out / 'replay' / f'fg-{h}'
        if ndk:
            subprocess.run([ndk / 'toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip', '--strip-unneeded', exe],
                           check=True)
        data = exe.read_bytes()
        if ndk:
            print(verify_elf(data, mode, h, payload[exe.name]))
        for module, name in modules.items():
            require(data.count(module) == (2 if name.startswith('ref_') else 1), 'linked ' + name)
        print(hashlib.sha256(data).hexdigest(), exe)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('mode', choices=('shaders', 'descriptor'))
    for path in ('fast', 'dd', 'out'):
        parser.add_argument(path, type=Path)
    parser.add_argument('--ndk', type=Path)
    args = parser.parse_args()
    rebuild(args.fast.resolve(), args.dd.resolve(), args.out.resolve(),
            args.mode, args.ndk.absolute() if args.ndk else None)
