"""Build the isolated dispatch and first-use probe. No device connection."""
import argparse
from pathlib import Path
import shutil
import subprocess
import sys

from rebuild import PARENT, HERE, build, change, compile_shaders, require

ROOT = PARENT.parent.parent
BASE = '57ac49c6e7e20f5f48a5aa9450013163101a7593b48b0f2da31b43fbacb3053a'
PATCH = '5f7f1306f30be71c8de2be6fc38b8c4833c33f22597fe801a704016bd240dc0d'
TREE = '6b6b1298d64f2b7f757422487a7a349219304a797f8334398a4bc5d72ef887fb'
WHOLE = '4408f6e81a4675a358696322770e5511471ddcb699641af8bb9c2d6ba20ae6d0'
ECO = 'f9b95413d54aee99a100940d841e8cd9d805f6c7ef08f515993d79b35be445af'


def restore_whole(export, out):
    """Recover the exact historical integer-center export in fresh scratch."""
    require(not out.exists() and not out.is_relative_to(export), 'fresh output outside the export')
    require(build.tree_digest(export) == ECO, 'paired camera and startup export')
    patch = HERE / 'dormant/quiet.patch'
    require(build.digest(patch) == '63101193f6fdba7e37d2013ee90498771a98c087fb770b09594304b1938add46',
            'startup recipe')
    shutil.copytree(export, out)
    folder = out / 'src/df/dispatch'
    for path in ('df_cam.comp', 'df_cam.h'):
        (folder / path).unlink()
    context = folder / 'df_context.cc'
    anchor = '#include "df_cam.h"'
    context.write_text(change(context.read_text(), 'namespace {\n' + anchor + '\n}', anchor))
    cmake = out / 'CMakeLists.txt'
    line = '    zerofg_df_cam_spv=joined_df_cam_spv\n'
    cmake.write_text(change(cmake.read_text(), line, ''))
    subprocess.run(['git', 'apply', '--no-index', '--reverse', patch], cwd=out, check=True)
    require(build.tree_digest(out) == WHOLE, 'reconstructed integer-center export')


def original_joined(tree):
    # Restore the exact earlier shader sources and rebuild just the four final
    # modules. The older cache timings were measured before whole-pixel reuse.
    from dispatch_option import stages
    patch = HERE / 'vote-whole.patch'
    require(build.digest(patch) == 'db26945f38d1c6433c4a9858d63f3b109fd9c1748c55d91a61b9dd6d67d9e25f',
            'whole-pixel recipe')
    folder = tree / 'src/df/dispatch'
    subprocess.run(['git', 'apply', '--no-index', '--reverse', '-p3', patch], cwd=folder, check=True)
    common = folder / 'df_common.glsl'
    require(common.read_bytes() == (tree / 'shaders/df/df_common.glsl').read_bytes(), 'ordinary helpers')
    for name, shader, flags in stages():
        if shader == 'df_final':
            subprocess.run([sys.executable, '-B', 'tools/compile_vulkan13_shader.py',
                            folder / 'df_final.comp', folder / (name + '.h'), 'zerofg_' + name + '_spv',
                            *['-D' + key for key in flags]], cwd=tree, check=True)
    common.unlink()


def control(export, out):
    """Accept a measured export. Always compare to the ABI-clean initial one."""
    require(not out.exists() and not out.is_relative_to(export), 'use a fresh directory outside the export')
    patch = HERE / 'first-use.patch'
    require(build.digest(patch) == PATCH, 'first-use changes')
    digest = build.tree_digest(export)
    if digest == BASE:
        return export
    require(digest in (TREE, WHOLE, ECO), 'expected a measured Auto export')
    copy = out / 'original'
    if digest == ECO:
        restore_whole(export, copy)
    else:
        shutil.copytree(export, copy)
    if digest in (WHOLE, ECO):
        original_joined(copy)
    else:
        subprocess.run(['git', 'apply', '--no-index', '--reverse', patch], cwd=copy, check=True)
    require(build.tree_digest(copy) == BASE, 'reconstructed control')
    return copy


def generate(export, out):
    require(build.tree_digest(export) == BASE, 'control source')
    kit = out / 'kit'
    kit.mkdir(parents=True)
    for file in ('submit.h', 'cache-hooks.h', 'cache-cases.h'):
        shutil.copyfile(HERE / file, kit / file)
    shutil.copyfile(ROOT / 'compositor/jsr_pipeline_cache.h', kit / 'jsr_pipeline_cache.h')
    src = (PARENT / 'kit.cc').read_text().split('Output run(trial::', 1)[0]
    src = change(src, '#include "trial/zerofg.h"', '#include "jsr_pipeline_cache.h"\n#include <ctime>')
    hook = 'VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL device_fn'
    src = change(src, hook, '#include "submit.h"\n#include "cache-hooks.h"\n' + hook)
    anchor = '    return vkGetDeviceProcAddr(d,name);'
    src = change(src, anchor, '''    if(!std::strcmp(name,"vkUpdateDescriptorSets")){
        underlying_updates=PFN_vkUpdateDescriptorSets(vkGetDeviceProcAddr(d,name));
        MUST(underlying_updates);
        return PFN_vkVoidFunction(observe_updates);
    }
    if(!std::strcmp(name,"vkCreateComputePipelines")){
        next_create=PFN_vkCreateComputePipelines(vkGetDeviceProcAddr(d,name));
        MUST(next_create);
        return PFN_vkVoidFunction(track_create);
    }
''' + anchor)
    src = change(src, '    double ms=-1.0;', '    double ms=-1.0;\n    uint32_t call=0,updates=0;\n    uint64_t ns=0;')
    src = change(src, '    fills=blits=0;', '    fills=blits=updates=writes=0;\n    const auto start=clocks();')
    src = change(src, '    result.fills=fills;',
                 '    result.ns=clocks()-start;result.call=updates;result.updates=writes;\n    result.fills=fills;')
    (kit / 'kit.cc').write_text(src + '#include "cache-cases.h"\n')
    return kit


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ('export', 'dd', 'out'):
        parser.add_argument(arg, type=lambda p: Path(p).resolve())
    parser.add_argument('--ndk', type=lambda p: Path(p).resolve())
    args = parser.parse_args()
    original = control(args.export, args.out)
    source = generate(original, args.out)
    compile_shaders(original, args.dd, args.out, source, args.ndk)
