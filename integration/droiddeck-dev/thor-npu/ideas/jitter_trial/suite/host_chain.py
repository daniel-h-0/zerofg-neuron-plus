"""Exercise a patched DroidDeck checkout with Linux Vulkan and synchronization validation."""
import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile


def check(source, includes, cc, direct_r8=False):
    src = source.resolve() / 'app/src/main/cpp/waylandcomp/src'
    if not (src / 'jitter_sr_hook.h').is_file():
        raise ValueError("expected the patched DroidDeck source directory")
    with tempfile.TemporaryDirectory(prefix='zero-chain-') as work:
        tmp = Path(work)
        # The desktop host never constructs either Android object.
        (tmp / 'android').mkdir()
        for file, name in [('native_window', 'ANativeWindow'), ('hardware_buffer', 'AHardwareBuffer')]:
            (tmp / 'android' / (file+'.h')).write_text(f'typedef struct {name} {name};\n')
        command = [cc, '-std=gnu11', '-O2', '-pthread', '-Wall', '-Wextra',
                   '-Wno-missing-field-initializers', '-Wno-unused-parameter',
                   '-I', str(tmp), '-I', str(src), '-I', str(src.parent/'generated'),
                   '-I', str(src.parent.parent/'shaders')]
        if direct_r8:
            command.append('-DZERO_HTP_DIRECT_R8=1')
        for path in includes:
            command.extend(('-I',str(path.resolve())))
        command.extend((str(Path(__file__).resolve().with_name('host_chain.c')),
                        '-o', str(tmp/'test'), '-l:libvulkan.so.1', '-lm'))
        subprocess.run(command, check=True, cwd=tmp)
        env = dict(os.environ, ZERO_TEMP_TEST='1', VK_INSTANCE_LAYERS='VK_LAYER_KHRONOS_validation',
                   VK_LAYER_ENABLES='VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT',
                   VK_LOADER_DEBUG='layer')
        result = subprocess.run([str(tmp/'test')], cwd=tmp, env=env, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, text=True, timeout=180 if direct_r8 else 90)
        print(result.stdout, end='')
        result.check_returncode()
        if direct_r8 and result.stdout.count("PASS direct cells ") != 2:
            raise ValueError("missing direct R8 coverage")
        if (result.stdout.count('Inserted device layer "VK_LAYER_KHRONOS_validation"') < 2 or
                re.search('VUID-|SYNC-HAZARD|Validation Error|UNASSIGNED-|error:', result.stdout, re.I) or
                not re.search(r'^PASS effects_chain frames=[1-9]\d* devices=2$', result.stdout, re.M)):
            raise ValueError("validation failed or incomplete")


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('source', type=Path)
    ap.add_argument('-I', type=Path, action='append', default=[])
    ap.add_argument('--cc', default=os.environ.get('CC', 'cc'))
    ap.add_argument('--direct-r8', action='store_true',
                    help='test HTP cell addressing, fallback and two outstanding Vulkan submissions')
    args = ap.parse_args()
    check(args.source, args.I, args.cc, args.direct_r8)
