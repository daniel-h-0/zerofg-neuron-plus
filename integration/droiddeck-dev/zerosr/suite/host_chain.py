"""Exercise a patched DroidDeck checkout with Linux Vulkan and synchronization validation."""
import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile
import sys


def check(source, includes, cc, direct_r8=False, continuous=False, zerosr=None, grid_retry=False):
    src = source.resolve() / 'app/src/main/cpp/waylandcomp/src'
    if not (src / 'jitter_sr_hook.h').is_file():
        raise ValueError("expected the patched DroidDeck source directory")
    if grid_retry and (continuous or direct_r8):
        raise ValueError("--grid-retry runs separately from --continuous and --direct-r8")
    if zerosr is not None and not continuous:
        raise ValueError("--zerosr requires --continuous")
    if continuous:
        # The ZeroSR repository calls the folder networks. Up to 22 December 2026 it was direct15.
        direct = (next((zerosr / n for n in ('networks', 'direct15') if (zerosr / n).is_dir()), zerosr) if zerosr is not None else
                  Path(__file__).resolve().parents[2] / 'ideas/neural_upscale/direct15')
        script = direct / 'check_continuous.py'
        if not script.is_file():
            raise ValueError("use --zerosr with a ZeroSR checkout containing networks/check_continuous.py")
        header = direct / 'grid_continuous.h' if zerosr is not None else Path(__file__).resolve().parents[1] / 'compositor/grid_continuous.h'
        if header.read_bytes() != (src / 'grid_continuous.h').read_bytes():
            raise ValueError("ZeroSR decoder weights differ from the compositor under test")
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
        display_filter = "spatial == 9" in (src/"effects_chain.c").read_text()
        if display_filter and not grid_retry:
            command.append('-DZERO_DISPLAY_FILTER=1')
        if grid_retry:
            command.extend(('-DZERO_GRID_RETRY=1', '-Wno-unused-function'))
        if direct_r8:
            command.append('-DZERO_HTP_DIRECT_R8=1')
        for path in includes:
            command.extend(('-I',str(path.resolve())))
        if not grid_retry:
            command.append(str(src/'hudframes.c'))
        command.extend((str(Path(__file__).resolve().with_name('host_chain.c')),
                        '-o', str(tmp/'test'), '-ldl' if grid_retry else '-l:libvulkan.so.1', '-lm'))
        subprocess.run(command, check=True, cwd=tmp)
        env = dict(os.environ, ZERO_TEMP_TEST='1', VK_INSTANCE_LAYERS='VK_LAYER_KHRONOS_validation',
                   VK_LAYER_ENABLES='VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT',
                   VK_LOADER_DEBUG='layer')
        if continuous:
            env['ZERO_CHECK_GRID'] = '1'
        # Synchronization validation of the extra direct-cell and identity
        # draws can exceed three minutes on a shared development machine.
        result = subprocess.run([str(tmp/'test')], cwd=tmp, env=env, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, text=True, timeout=420 if direct_r8 or grid_retry else 240)
        print(result.stdout, end='')
        result.check_returncode()
        if (result.stdout.count('Inserted device layer "VK_LAYER_KHRONOS_validation"') < (4 if grid_retry else 2) or
                re.search('VUID-|SYNC-HAZARD|Validation Error|UNASSIGNED-|error:', result.stdout, re.I)):
            raise ValueError("validation failed or incomplete")
        if grid_retry:
            for mode in ("direct", "unbound"):
                if f"PASS Grid Lite 1440x810->1920x1080 {mode} changed=0/58060800" not in result.stdout:
                    raise ValueError(f"missing {mode} retry comparison")
            return
        if continuous:
            subprocess.run([sys.executable, '-B', script, '--readback', tmp], check=True)
        if any(not re.search(rf'^PASS visible phase rotation={i} tsr={tsr} verified draws=[1-9]\d*$', result.stdout, re.M)
               for i in range(4) for tsr in range(2)):
            raise ValueError("missing visible phase coverage")
        if (result.stdout.count("PASS discarded input ") != 10 or
                result.stdout.count("PASS accumulator fallback, repeats, gaps, cut and resize") != 2 or
                result.stdout.count("PASS discarded direct NPU fold") != 2 or
                result.stdout.count("PASS discarded unbound input") != 2 or
                result.stdout.count("PASS discarded paired inputs") != 2):
            raise ValueError("missing abandoned input coverage")
        if ("VKP_KNOT_IMPORT" in (src/"effects_chain.h").read_text() and
                result.stdout.count("PASS private knot buffer import, ownership and fallback") != 2):
            raise RuntimeError("missing private knot buffer coverage")
        if display_filter and result.stdout.count("PASS ZeroSR display filter direct and generated") != 2:
            raise ValueError("missing display filter coverage")
        if result.stdout.count("PASS current picture throughout short holds below the worker draw count") != 2:
            raise ValueError("missing short-stay source coverage")
        if ((src/"zsr_missed_frag.h").is_file() and
                result.stdout.count("PASS missed response edges, resize and disabled or unavailable pipeline") != 2):
            raise ValueError("missing late response coverage")
        if result.stdout.count("PASS one network for every ratio") != 2:
            raise ValueError("missing any-ratio coverage")
        if result.stdout.count("PASS declined pair repeats") != 2:
            raise ValueError("missing real-only fallback coverage")
        if result.stdout.count("PASS packed current and ") != 3:
            raise ValueError("missing same-source packed feature coverage")
        if direct_r8 and result.stdout.count("PASS direct cells ") != 2:
            raise ValueError("missing direct R8 coverage")
        if (not re.search(r'^PASS submission receipts written=[1-9]\d* withheld=[1-9]\d*$', result.stdout, re.M) or
                result.stdout.count("PASS paired receipts unchanged=") != 2 or
                result.stdout.count("PASS paired receipt recheck") != 2):
            raise ValueError("missing submission receipt coverage")
        if result.stdout.count("PASS continuous commit identity, display adjacency and receipts") != 1:
            raise ValueError("missing guarded continuous source coverage")
        if not re.search(r'^PASS adaptive Lite receipts armed=[1-9]\d*$', result.stdout, re.M):
            raise ValueError("missing adaptive Lite receipt coverage")
        if not re.search(r'^PASS effects_chain frames=[1-9]\d* devices=2$', result.stdout, re.M):
            raise ValueError("validation failed or incomplete")


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('source', type=Path)
    ap.add_argument('-I', type=Path, action='append', default=[])
    ap.add_argument('--cc', default=os.environ.get('CC', 'cc'))
    ap.add_argument('--grid-retry', action='store_true', help='compare discarded and submitted 810p Grid Lite inputs')
    ap.add_argument('--direct-r8', action='store_true',
                    help='test HTP cell addressing, fallback and two outstanding Vulkan submissions')
    ap.add_argument('--continuous', action='store_true', help='compare GPU pixels to NumPy Grid reference')
    ap.add_argument('--zerosr', type=Path, help='standalone ZeroSR reference checkout for --continuous')
    args = ap.parse_args()
    check(args.source, args.I, args.cc, args.direct_r8, args.continuous, args.zerosr, args.grid_retry)
