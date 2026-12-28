"""Replay a single bounded planner change on the original GPU-only time path."""
import argparse
import hashlib
import runpy
from pathlib import Path
import subprocess

import sweep
from worker import HERE, WRAPPER, change, link, require

ENGINE = '854d1889bcc5b479510debba77e16ec0c4dd1af5a3d8b065eefc6a62d562dbd0'
PACER = 'c2423d8a53970288ce4f246aa2da694379a33599a9b6901b2e0afe425afcd18e'


def checked(path, pin):
    require(hashlib.sha256(path.read_bytes()).hexdigest() == pin, 'source mismatch ' + path.name)
    return path.read_text()


def extract(txt, start, end):
    i = txt.index(start)
    return txt[i:txt.index(end, i)]


def source(dd, paired):
    cpp = dd / 'app/src/main/cpp/waylandcomp/src'
    base = checked(cpp / 'framegen_zerofg.cpp', WRAPPER['cpp'])
    engine = checked(cpp / 'framegen_engine.cpp', ENGINE)
    checked(paired / 'trial/include/zerofg/inline_pacer.h', PACER)
    pacer = extract(engine, 'zerofg::InlinePacer g_pacer;', 'int g_pacer_last_held;') + 'int g_pacer_last_held;\n'
    pacer += extract(engine, 'uint32_t fge_pacer_plan(', 'void fge_forget_targets(')
    trial = runpy.run_path(str(HERE.parents[3] / 'app/gpu/fast_drop.py'))
    candidate = trial['patch'](base.encode()).decode()
    return base, candidate, pacer


def matrix_source(dd, paired, out):
    base, candidate, pacer = source(dd, paired)
    out.mkdir()
    (out / 'pace.inc').write_text(pacer)
    for name, src in [('current', base), ('drop', candidate)]:
        txt = extract(src, 'constexpr uint64_t kBreakNs', 'void load_device_functions()')
        clock = extract(txt, 'uint64_t now_ns()', 'void reset_pacing()')
        txt = change(txt, clock, 'uint64_t now_ns(){return issued;}\n')
        txt += extract(src, 'void zfg_configure(', 'void zfg_telemetry(')
        (out / (name + '.inc')).write_text(txt)


def matrix(dd, paired, out):
    matrix_source(dd, paired, out)
    command = ['c++', '-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror',
               '-I', out, '-I', paired / 'trial/include', HERE / 'plan_matrix.cpp', '-o', out / 'matrix']
    subprocess.run(command, check=True)
    subprocess.run([out / 'matrix'], check=True)


def build(dd, paired, out, existing, ndk, trial='drop'):
    _, candidate, pacer = source(dd, paired)
    kit = sweep.prepare(existing, dd, paired, out, existing)
    aligned = trial in ('even', 'join')
    if aligned:
        from alignment import variant
        original = checked(paired / 'trial/include/zerofg/inline_pacer.h', PACER)
        (kit / 'trial.h').write_text(variant(original))
        alternate = pacer.replace('zerofg::InlinePacer', 'zerofg::TrialPacer')
        pacer = '#ifdef EVEN_TEST\n' + alternate + '\n#else\n' + pacer + '\n#endif\n'
    (kit / 'pace.inc').write_text(pacer)
    (kit / 'adapter.cpp').write_text(candidate)
    template = (kit / 'CMakeLists.txt').read_text()
    template = change(template, '"\x24{cpp}/waylandcomp/src/framegen_zerofg.cpp"',
                      '"\x24{ADAPTER}"')
    if aligned:
        template += '\nif(EVEN_TEST)\n target_compile_definitions(fg-1080 PRIVATE EVEN_TEST=1)\nendif()\n'
    (kit / 'CMakeLists.txt').write_text(template)
    src = (kit / 'kit.cc').read_text()
    src = '#include <mutex>\n#include "zerofg/inline_pacer.h"\n' + src
    if aligned:
        marker = '#include "zerofg/inline_pacer.h"\n'
        src = change(src, marker, marker + '#include "trial.h"\n')
    (kit / 'kit.cc').write_text(src)
    header = (HERE / 'sweep.h').read_text()
    prefix = extract(header, '// Six consecutive', 'struct Timing {')
    prefix += extract(header, 'unsigned checksum(', 'Timing group(')
    (kit / 'worker.h').write_text(prefix + (HERE / 'plan_worker.h').read_text())
    original = dd / 'app/src/main/cpp/waylandcomp/src/framegen_zerofg.cpp'
    recipes = {'current': ('current', [f'-DADAPTER={original}']),
               'drop': ('current', [f'-DADAPTER={kit / "adapter.cpp"}'])}
    if trial == 'even':
        del recipes['drop']
        recipes['even'] = ('current', [f'-DADAPTER={original}', '-DEVEN_TEST=1'])
    elif trial == 'join':
        recipes['join'] = ('current', [f'-DADAPTER={kit / "adapter.cpp"}', '-DEVEN_TEST=1'])
    link(dd, paired, kit, out, ndk, recipes=recipes)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('dd', 'paired', 'out', '--existing', '--ndk'):
        parser.add_argument(name, type=lambda p: Path(p).resolve())
    parser.add_argument('--trial', choices=('drop', 'even', 'join'), default='drop')
    args = parser.parse_args()
    if args.existing:
        build(**vars(args))
    else:
        require(args.ndk is None and args.trial == 'drop', 'NDK and pacing options need a packet')
        matrix(args.dd, args.paired, args.out)
