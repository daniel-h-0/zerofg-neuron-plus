"""Exercise real dispatch, all seven missing module/pipeline cases and hot resize recovery on CPU."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile

from retry import build, sequence
from device_build import HERE, change, harness, require
from device_score import signed
from sweep_score import FOLD_MODULES


def prepare(host, dd, folder):
    kit = folder / 'kit'
    harness(kit)
    shutil.copyfile(HERE / 'reject.h', kit / 'reject.h')
    path = kit / 'kit.cc'
    source = change(path.read_text(), '#include "observe.h"', '#include "observe.h"\n#include "reject.h"')
    path.write_text(change(source, 'return PFN_vkVoidFunction(observed);', '''return PFN_vkVoidFunction(reject_shader);
    if(!std::strcmp(name,"vkCreateComputePipelines"))return PFN_vkVoidFunction(reject_pipeline);'''))
    path = kit / 'observe.h'
    props = '    vkGetPhysicalDeviceProperties2(d,props);'
    path.write_text(change(path.read_text(), props, props + '\n    if(std::getenv("TURN_UNSUPPORTED"))return;'))
    stream = (HERE.parent / 'stream.h').read_text()
    stream = change(stream, '''        const auto stage=args[0]==1?2u:8u;
        MUST(stages[arm]&stage);''', '')
    stream = change(stream, '''    for(arm=0;arm<count && std::strcmp(argv[1],labels[arm]);++arm){}
    MUST(arm<count);''', '    MUST(!std::strcmp(argv[1],"control"));')
    stream = change(stream, '        if(args[1]){', r'''        if(args[1] && sequence){
            MUST(!pending && refused==bool(std::getenv("TURN_FAIL")));
            unsetenv("TURN_FAIL");
            std::fprintf(stderr,"resize=unsupported\n");
            MUST(fg->Resize(W-16,H,images[0].im.format,images[2].im.format)==zerofg::Status::kSuccess);
            std::fprintf(stderr,"resize=qualified\n");
            MUST(fg->Resize(W,H,images[0].im.format,images[2].im.format)==zerofg::Status::kSuccess);
        }
        if(args[1]){''')
    (kit / 'compare.h').write_text(stream)
    for arm in ('current', 'arc'):
        flags = ['-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release', f'-DSTENCIL_SOURCE={kit}', f'-DDD_DIR={dd}',
                 f'-DFG_DIR={host}/trial', f'-DFAST_LIB={host}/{arm}/plain/libzerofg.a']
        for cmd in (['-S', HERE.parents[1], '-B', folder / arm, *flags],
                    ['--build', folder / arm, '--parallel', os.environ.get('THOR_JOBS', '1')]):
            subprocess.run(['cmake', *cmd], check=True, stdout=sys.stderr)


def receipt(data):
    return hashlib.sha256(data).hexdigest()


def verify(study, host, dd, folder):
    modules = json.loads(signed(host / 'modules.json', FOLD_MODULES))
    active = set(modules['arc'].values())
    require(len(active) == 7, 'ambiguous extra stages')
    prepare(host, dd, folder)
    results = []
    for h in (720, 1080):
        program = build(study, h, folder)
        items = [item for item in sequence(program, h)
                 if item[0] in ('lead', 'continued', 'continued_again', 'unrelated', 'held')]
        require(len(items) == 5, 'unexpected controls')
        source = b''.join(struct.pack('<II', count, reset) + a.tobytes() + b.tobytes()
                          for _, a, b, reset, count in items + items[:2])
        size = h * (h * 16 // 9) * 4
        lengths = [count * size for _, _, _, _, count in items + items[:2]]

        def replay(arm, **flags):
            result = subprocess.run([folder / arm / f'fg-{h}', 'control'], cwd=folder, capture_output=True,
                                    input=source, env=dict(os.environ, **flags))
            log = result.stderr.decode()
            if (result.returncode or len(result.stdout) != sum(lengths)
                    or any(s in log for s in ('SYNC-', 'VUID-', 'Validation Error'))):
                raise RuntimeError(log[-3000:])
            original, resized = log.split('resize=unsupported\n')
            smaller, rebuilt = resized.split('resize=qualified\n')

            def seen(text):
                return {s[7:] for s in text.splitlines() if s.startswith('module=')}

            require(not seen(smaller) & active, 'camera at unsupported dimensions')
            unsupported = 'TURN_UNSUPPORTED' in flags
            stage = modules['ordinary' if unsupported else 'base']['df_cam']
            require(stage in seen(original) and stage in seen(rebuilt), 'wrong underlying dispatch')
            selected = arm == 'arc' and not unsupported
            require(seen(rebuilt) & active == (active if selected else set()), 'hot rebuild selection')
            if 'TURN_FAIL' not in flags:
                require(seen(original) & active == (active if selected else set()), 'cold selection')
            rows = []
            offset = 0
            for length in lengths:
                rows.append(receipt(result.stdout[offset:offset + length]))
                offset += length
            return rows

        ordinary = replay('current')
        camera = replay('arc')
        require(camera[:2] == camera[-2:] and ordinary[:2] == ordinary[-2:], 'reset mismatch')
        require(all(a != b for a, b in zip(ordinary[:3], camera[:3])), 'need three distinct recoveries')
        require(camera[3:5] == ordinary[3:5], 'unrelated edit or hold changed')
        native = replay('current', TURN_UNSUPPORTED='1')
        require(replay('arc', TURN_UNSUPPORTED='1') == native, 'ordinary driver mismatch')
        cases = []
        for name, code in modules['arc'].items():
            for stage in ('shader', 'pipeline'):
                rows = replay('arc', TURN_FAIL=code, **({'TURN_PIPELINE': '1'} if stage == 'pipeline' else {}))
                full = name.startswith('df_fold_')
                require(rows[:5] == (camera if full else ordinary)[:5], f'{h} {stage}/{name} cold')
                require(rows[-2:] == camera[-2:], f'{h} {stage}/{name} hot')
                cases.append(dict(stage=stage, module=name, fallback='camera' if full else 'dispatch'))
                print(h, stage, name, file=sys.stderr, flush=True)
        results.append(dict(height=h, source=receipt(source), dispatch=ordinary, camera=camera,
                            unsupported=native, cases=cases))
    return results


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ('study', 'host', 'dd'):
        parser.add_argument(arg, type=lambda v: Path(v).resolve())
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        print(json.dumps(verify(**vars(args), folder=Path(tmp)), indent=2))
