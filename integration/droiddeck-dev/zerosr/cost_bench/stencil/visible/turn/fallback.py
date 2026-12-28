"""Reject creation of each extra shader or pipeline on the production dispatch path."""
import argparse
import gzip
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile

from device_build import HERE, change, harness, require
from device_score import PACKET, signed
from turn_packet import CLIPS


def build(host, dd, out):
    kit = out / 'kit'
    harness(kit)
    shutil.copyfile(HERE / 'reject.h', kit / 'reject.h')
    path = kit / 'kit.cc'
    text = change(path.read_text(), '#include "observe.h"', '#include "observe.h"\n#include "reject.h"')
    text = change(text, 'return PFN_vkVoidFunction(observed);', '''return PFN_vkVoidFunction(reject_shader);
    if(!std::strcmp(name,"vkCreateComputePipelines"))return PFN_vkVoidFunction(reject_pipeline);''')
    path.write_text(text)
    path = kit / 'compare.h'
    text = change(path.read_text(), '    MUST(fg);', '''    MUST(fg);
    if (std::getenv("TURN_SMALLER")) {
        MUST(fg->Resize(W-16,H,images[0].im.format,images[2].im.format)==zerofg::Status::kSuccess);
        return;
    }''')
    path.write_text(change(text, '    measure();', '''    measure();
    MUST(!pending && refused==bool(std::getenv("TURN_FAIL")));'''))
    flags = ['-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release', f'-DSTENCIL_SOURCE={kit}', f'-DDD_DIR={dd}',
             f'-DFG_DIR={host}/trial', f'-DFAST_LIB={host}/arc/plain/libzerofg.a']
    for cmd in (['-S', HERE.parents[1], '-B', out / 'replay', *flags],
                ['--build', out / 'replay', '--parallel', os.environ.get('THOR_JOBS', '1')]):
        subprocess.run(['cmake', *cmd], check=True, stdout=sys.stderr)


def subset(packets, source, folder, height):
    # Select the same unambiguous single-phase rescue at each height.
    signed(source / f'clip-{height}.gz', CLIPS[height])
    frame_bytes = height * (height * 16 // 9) * 4
    selected = None
    with gzip.open(source / f'clip-{height}.gz', 'rb') as f:
        for item in packets:
            id_, gap, reset = struct.unpack('<III', f.read(12))
            require(id_ == item['id'] and gap == item['gap'], 'packet order')
            data = f.read(frame_bytes * (gap + 1))
            if item['seed'] == 242 and item['group'] == 'combined':
                require(selected is None and gap == 2 and reset and item['changed'], 'expected rescue')
                require(hashlib.sha256(bytes((gap, 242)) + data).hexdigest() == item['packet'], 'selected input')
                with gzip.open(folder / f'clip-{height}.gz', 'wb') as short:
                    short.write(struct.pack('<III', 0, gap, reset))
                    short.write(data)
                selected = item
        require(not f.read(1) and selected is not None, 'missing or trailing pair')
    return selected


def exercise(host, fixtures, dd):
    packets = json.loads(signed(fixtures / 'arc3-packet.json', PACKET))
    identities = json.loads((host / 'modules.json').read_bytes())['arc']
    require(len(identities) == 5 and len(set(identities.values())) == 5, 'experimental modules')
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        build(host, dd, folder)
        results = []
        for h in (720, 1080):
            chosen = subset(packets[str(h)], fixtures, folder, h)
            output = folder / f'dump-{h}-0.rgba'

            def call(**env):
                output.unlink(missing_ok=True)
                result = subprocess.run([folder / f'replay/fg-{h}'], cwd=folder, check=False, capture_output=True,
                                        env=dict(os.environ, ARC_DUMP='1', ARC_REPEAT='1', **env))
                log = result.stderr.decode()
                if result.returncode or any(s in log for s in ('SYNC-', 'VUID-', 'Validation Error')):
                    raise RuntimeError(log[:2000])
                return {s[7:] for s in log.splitlines() if s.startswith('module=')}

            require(not call(TURN_SMALLER='1').intersection(identities.values()) and not output.exists(),
                    'camera modules loaded outside qualified size')
            require(set(identities.values()) <= call(), 'missing active modules')
            require(hashlib.sha256(output.read_bytes()).hexdigest() == chosen['arc']['digest'], 'active route')
            checks = []
            for name, code in identities.items():
                for stage in ('shader', 'pipeline'):
                    call(TURN_FAIL=code, **({'TURN_PIPELINE': '1'} if stage == 'pipeline' else {}))
                    require(hashlib.sha256(output.read_bytes()).hexdigest() == chosen['current']['digest'],
                            'incomplete fallback ' + stage + ' ' + name)
                    checks.append([stage, name])
            results.append(dict(height=h, packet=chosen['packet'], fallback=checks))
    return results


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('host', 'fixtures', 'dd'):
        parser.add_argument(key, type=lambda p: Path(p).resolve())
    print(json.dumps(exercise(**vars(parser.parse_args())), indent=2))
