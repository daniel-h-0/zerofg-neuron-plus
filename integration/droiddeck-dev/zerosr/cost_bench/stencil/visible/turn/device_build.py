"""Build two standalone offscreen programs for each height without connecting to a device."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import zlib

from probe import HERE, build, change, compile_shaders, patch, require, shader, shaders
from cache_probe import ECO


def harness(kit):
    kit.mkdir(parents=True)
    src = (HERE.parents[1] / 'kit.cc').read_text().split('Output run(trial::', 1)[0]
    src = change(src, '#include "trial/zerofg.h"\n', '')
    device = 'VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL device_fn'
    src = change(src, device, '#include "observe.h"\n' + device)
    first = src.index('\n', src.index(device)) + 1
    src = src[:first] + '    if(!std::strcmp(name,"vkCreateShaderModule"))return PFN_vkVoidFunction(observed);\n' + src[first:]
    instance = 'VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL instance_fn'
    first = src.index('\n', src.index(instance)) + 1
    src = src[:first] + '''#ifndef __ANDROID__
    if(!std::strcmp(name,"vkGetPhysicalDeviceProperties2"))return PFN_vkVoidFunction(simulated);
#endif
''' + src[first:]
    src = change(src, 'double ms=-1.0;', 'double ms=-1.0,record_ms=-1.0;')
    src = change(src, '    Output result;', '    Output result;\n    auto started=Clock::now();')
    src = change(src, '    result.fills=', '    result.record_ms=elapsed(started);\n    result.fills=')
    (kit / 'kit.cc').write_text('#include <chrono>\n#include "control_error.cpp"\n' + src + '#include "compare.h"\n')
    for name in ('observe.h', 'compare.h'):
        shutil.copyfile(HERE / name, kit / name)
    shutil.copyfile(HERE.parent / 'control_error.cpp', kit / 'control_error.cpp')


def key(data):
    return f'{len(data)}/{zlib.crc32(data):08x}'


def produce(export, dd, out, ndk, diagnose=False):
    require(build.tree_digest(export) == ECO, 'use the exact combined production export')
    require(not any(out.is_relative_to(x) for x in (dd, export, HERE.parents[1])), 'fresh external output')
    out.mkdir()
    candidate = out / 'trial'
    shutil.copytree(export, candidate)
    patch(candidate, measured=True)
    new = dict(shaders(candidate))
    expected = json.loads((HERE / 'modules.json').read_text())['candidate']
    require({name: hashlib.sha256(data).hexdigest() for name, data in new.items()} == expected, 'camera shader')
    base = {p.stem: build.binary(p.read_bytes()) for p in sorted((export / 'src/df/dispatch').glob('df_*.h'))}
    normal = {name: build.binary(shader(export, name).read_bytes()) for name in base}
    modules = [*normal.values(), *base.values(), *new.values()]
    require(len(set(map(key, modules))) == 19, 'unexpected or ambiguous shader identity')
    (out / 'modules.json').write_text(json.dumps({k: {name: key(data) for name, data in group.items()}
                                                  for k, group in [('ordinary', normal), ('base', base), ('arc', new)]},
                                                 indent=2) + '\n')
    harness(out / 'kit')
    for arm, source in (('current', export), ('arc', candidate)):
        if arm == 'arc' and diagnose:
            # Keep the original control executable unchanged.
            header = out / 'kit/compare.h'
            shutil.copyfile(HERE / 'instability.h', out / 'kit/instability.h')
            text = change(header.read_text(), 'void grade(', '#include "instability.h"\nvoid grade(')
            check = '                    MUST(q.frames==p.reports.front().frames);'
            header.write_text(change(text, check, '''                    if (q.frames!=p.reports.front().frames) {
                        for(unsigned phase=0;phase<q.frames.size();++phase)
                            instability(p.id,phase+1,round,p.reports.front().frames[phase],q.frames[phase]);
                    }
''' + check))
        compile_shaders(source, dd, out / arm, out / 'kit', ndk)
        for h in (720, 1080):
            product = out / arm / 'replay' / f'fg-{h}'
            exe = out / f'{arm}-{h}'
            if ndk:
                strip = ndk / 'toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip'
                subprocess.run([strip, '--strip-unneeded', product, '-o', exe], check=True)
            else:
                shutil.copy2(product, exe)
            blob = exe.read_bytes()
            for code in modules:
                require(blob.count(code) == int(arm == 'arc' or code not in new.values()), 'absent or duplicated module')
            print(exe.name, build.digest(exe), flush=True)
    require(build.tree_digest(export) == ECO, 'changed control source')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for key_name in ('export', 'dd', 'out', '--ndk'):
        parser.add_argument(key_name, type=lambda p: Path(p).resolve())
    parser.add_argument('--diagnose', action='store_true', help='report extent of any mismatch, then abort')
    produce(**vars(parser.parse_args()))
