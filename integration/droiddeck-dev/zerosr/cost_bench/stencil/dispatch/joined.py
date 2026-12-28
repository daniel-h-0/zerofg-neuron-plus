"""Opt into both ReallyZero dispatch changes in a fresh copy, or replay them against the original."""

import argparse
import csv
import json
import math
from pathlib import Path
import shutil
import subprocess
import tempfile

from dispatch_option import HERE, build, prepare, require, shader, stages, verify_export, verify_inputs
from rebuild import change, prepare_descriptor, verify_elf
from scores import DRIVER, load, validate

TREE = '2652020494724cf0826166f3a47d9c972d6ff2803e48f723586db7624a31b5a4'
CHECKS = 'd75b3515d1eb638ab0b98d3a3c181e82bac647846d022add55870f4a7cd4bbf4'
PACKET = '089d5f52499a4b1f193812e7dacfdf4b82b3cc65ceca0936113d935d9b4c9be6'
LABELS = ('fresh', 'resume', 'held', 'unknown', 'retry', 'cut', 'nearest')


def inputs():
    verify_inputs()
    require(build.digest(HERE / 'joined.h') == CHECKS, 'joined checks')
    require(build.digest(HERE / 'joined.sha256') == PACKET, 'joined manifest')
    return dict(line.split()[::-1] for line in (HERE / 'joined.sha256').read_text().splitlines())


def merge(fast, descriptor, out):
    """The descriptor trial modifies only the context. The combo trial modifies only shaders."""
    prepare(fast, out, 'combo')
    path = 'src/df/df_context.cc'
    require(build.digest(out / path) == build.digest(fast / path), 'unchanged host source')
    shutil.copyfile(descriptor / path, out / path)
    require(build.tree_digest(out) == TREE, 'joined tree')
    verify_export(fast)


def option(fast, out):
    inputs()
    verify_export(fast)
    require(not out.is_relative_to(fast) and not out.is_relative_to(HERE.parent), 'external scratch')
    out.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=out.parent) as folder:
        host = Path(folder) / 'descriptor'
        prepare(fast, host, 'descriptor')
        merge(fast, host, out)


def kit_files(kit):
    shutil.copyfile(HERE / 'joined.h', kit / 'joined.h')
    text = (kit / 'kit.cc').read_text()
    start = '        (void)declared;(void)nearest;\n        fg->BeginReallyZeroBatch();'
    text = change(text, start, '''        if(declared)fg->BeginReallyZeroCutBatch();
        else if(nearest)fg->BeginReallyZeroNearestBatch();
        else fg->BeginReallyZeroBatch();''', 2)
    text = change(text, '#include "desc-cases.h"', '#include "joined.h"\n#include "desc-cases.h"')
    (kit / 'kit.cc').write_text('#include <type_traits>\n' + text)
    main = kit / 'main.h'
    main.write_text(change(main.read_text(), '    tests(rounds);', '    tests(rounds);\n    joined_checks();'))


def linked(fast, trial, data):
    for name, _, _ in stages():
        original, changed = (build.binary(shader(t, name).read_bytes()) for t in (fast, trial))
        require(original != changed and data.count(original) == data.count(changed) == 1, name)


def replay(fast, dd, out, ndk):
    manifest = inputs()
    verify_export(fast)
    require(not any(out.is_relative_to(p) for p in (fast, dd, HERE.parent)), 'external scratch')
    out.mkdir(parents=True)
    kit = out / 'kit'
    kit.mkdir()
    trial = out / 'joined'
    prepare_descriptor(fast, out, kit, not ndk)
    merge(fast, out / 'descriptor', trial)
    kit_files(kit)
    # Several arrays live at global scope. Renaming just the C++ namespace
    # would let the linker discard one variant while retaining its byte count.
    definitions = [f'-Dzerofg_{n}_spv=trial_{n}_spv' for n, _, _ in stages()]
    build.compile_pair(fast, trial, dd, out, kit, ndk, definitions=definitions)
    require(build.tree_digest(trial) == TREE, 'joined tree after compilation')
    verify_export(fast)
    for height in (720, 1080):
        exe = out / 'replay' / f'fg-{height}'
        if ndk:
            strip = ndk / 'toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip'
            subprocess.run([strip, '--strip-unneeded', exe], check=True)
            print(verify_elf(exe.read_bytes(), 'joined', height, manifest[exe.name]))
        linked(fast, trial, exe.read_bytes())
        print(build.digest(exe), exe)


def extras(lines, driver, h):
    rows = [s.split(',') for s in lines if s.startswith('joined,')]
    require(len(rows) == 2 * len(LABELS), 'extra schedule')
    proof, samples = {}, []
    init = {}
    for index, row in enumerate(rows):
        order, step = divmod(index, len(LABELS))
        mult = (2, 4, 3, 4, 4, 4, 3)[step]
        require(len(row) == 15, 'extra fields')
        require(list(map(int, row[1:6])) == [DRIVER[driver], h, order, step, mult], 'extra order')
        crc, old, new = map(int, row[6:9])
        require(0 <= crc < 2**32 and proof.setdefault(step, crc) == crc, 'extra repeat')
        # Unknown sequences disable phase reuse, including the pyramid.
        require(old == (32 if h == 720 else 36) * (mult - 1), 'ordinary calls')
        require(new == (10 * (mult - 1) if step == 3 else 8 * (mult - 1) + 2), 'joined calls')
        times = list(map(float, row[9:]))
        require(all(math.isfinite(t) and t > 0 for t in times), 'extra measurements')
        require(init.setdefault(order, times[:2]) == times[:2], 'object timestamps')
        samples.append([order, LABELS[step], crc, old, new, *times])
    return samples


def score_file(path, driver, h):
    if driver == 'host':
        r = load(path, 'descriptor', 'host', h)
    else:
        manifest = inputs()
        meta = json.loads(path.with_suffix('.json').read_text())
        require(meta['result'] == 0 and meta['app'] == manifest[f'fg-{h}'] and meta['driver'] == driver,
                'phone executable')
        with path.open() as f:
            r = validate(list(csv.DictReader(f)), 'descriptor', driver, h)
        before = json.loads((HERE / 'hardware.json').read_text())['descriptor']['sources']
        matches = [s['identity'] for s in before if (s['driver'], s['height']) == (driver, h)]
        require(matches == [r['digest_without_timings']], 'recorded controls')
    r['joined'] = r.pop('descriptor')
    r['csv'] = build.digest(path)
    r['extra_fields'] = ('trial_first case crc calls0 calls1 init0_ns init1_ns cpu0_ns cpu1_ns '
                         'gpu0_ms gpu1_ms').split()
    r['extra'] = extras(path.with_suffix('.err').read_text().splitlines(), driver, h)
    return r


def score(root, host=False):
    inputs()
    if not host:
        require(build.digest(root / 'SHA256SUMS') == PACKET, 'phone packet')
    drivers = ('host',) if host else ('system', 'turnip')
    return [score_file(root / f'{d}-fg-{h}.csv', d, h) for d in drivers for h in (720, 1080)]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    verbs = parser.add_subparsers(dest='verb', required=True)
    for op, paths in [('option', ['fast', 'out']), ('replay', ['fast', 'dd', 'out']), ('score', ['root'])]:
        p = verbs.add_parser(op)
        for name in paths:
            p.add_argument(name, type=Path)
        if op == 'replay':
            p.add_argument('--ndk', type=Path)
        elif op == 'score':
            p.add_argument('--host', action='store_true')
    args = parser.parse_args()
    if args.verb == 'option':
        option(args.fast.resolve(), args.out.resolve())
        print(TREE, args.out)
    elif args.verb == 'replay':
        replay(args.fast.resolve(), args.dd.resolve(), args.out.resolve(), args.ndk.absolute() if args.ndk else None)
    else:
        print(json.dumps(score(args.root, args.host), indent=2))


if __name__ == '__main__':
    main()
