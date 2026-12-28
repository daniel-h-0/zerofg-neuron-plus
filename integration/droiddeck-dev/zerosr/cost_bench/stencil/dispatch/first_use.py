"""Compare first-use costs and mixed image routes against the production dispatch export."""
import argparse
from pathlib import Path
import shutil
import subprocess

import cache_probe
from rebuild import HERE, PARENT, build, change, require

def kit_source(fast, out):
    kit = cache_probe.generate(fast, out)
    for name in ('first-hooks.h', 'first-cases.h'):
        shutil.copyfile(HERE / name, kit / name)
    path = kit / 'kit.cc'
    src = path.read_text()
    src = change(src, '#include <ctime>', '#include <ctime>\n#include "trial/zerofg.h"')
    src = change(src, '#include "submit.h"', '#include "submit.h"\n#include "first-hooks.h"')
    hook = '    return vk_loader_gipa()(i,name);'
    src = change(src, hook, '''#ifndef __ANDROID__
    if(!std::strcmp(name,"vkGetPhysicalDeviceProperties2"))return PFN_vkVoidFunction(selected_properties);
#endif
''' + hook)
    anchor = '        a.creation_facts_known=true;'
    src = change(src, anchor, '''        if(crop_case && i<2){
            a.width=W+16;a.height=H+16;
            a.active_rect={0,0,W,H};
            a.format=VK_FORMAT_A2B10G10R10_UNORM_PACK32;
        }
''' + anchor)
    src = change(src, 'create.extent={W,H,1}', 'create.extent={a.width,a.height,1}')
    # The original test shell has separate strongly typed run functions
    # for the two namespaces. Keep its ABI conversion and sensor placement.
    original = (PARENT / 'kit.cc').read_text()
    start = original.index('Output run(trial::')
    body = original[start:original.index('#include "scenes.h"', start)]
    body = change(body, '    fills=blits=0;', '    fills=blits=updates=writes=0;\n    const auto start=clocks();')
    body = change(body, '    result.fills=fills;',
                  '    result.ns=clocks()-start;result.call=updates;result.updates=writes;\n    result.fills=fills;')
    frame = (HERE / 'cache-cases.h').read_text().split('long file_bytes()', 1)[0]
    src = change(src, '#include "cache-cases.h"', body + frame + '#include "first-cases.h"')
    path.write_text(src)
    return kit


def replay(fast, dd, out, ndk):
    fast = cache_probe.control(fast, out)
    kit = kit_source(fast, out)
    option = out / 'option-tree'
    shutil.copytree(fast, option)
    patch = HERE / 'first-use.patch'
    subprocess.run(['git', 'apply', '--no-index', patch], cwd=option, check=True)
    require(build.tree_digest(option) == cache_probe.TREE, 'first-use export')
    build.compile_pair(fast, option, dd, out, kit, ndk)
    require(build.tree_digest(option) == cache_probe.TREE, 'first-use after build')
    for height in (720, 1080):
        binary = out / f'replay/fg-{height}'
        if ndk:
            strip = ndk / 'toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip'
            subprocess.run([strip, '--strip-unneeded', binary], check=True)
        print(build.digest(binary), binary)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ('export', 'dd', 'out'):
        parser.add_argument(arg, type=lambda p: Path(p).resolve())
    parser.add_argument('--ndk', type=lambda p: Path(p).resolve())
    args = parser.parse_args()
    replay(args.export, args.dd, args.out, args.ndk)
