"""Replay unchanged GPU cut decisions under CPU Vulkan and recover the aggregate evidence."""
import argparse
import csv
import hashlib
import json
import math
import os
from pathlib import Path
import shutil
import subprocess
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from device_build import change, harness, require
from device_score import signed
from station_score import packets, sha
from turn_score import CANDIDATE, renderer

PIN = '77c9268f03ea711d14996ca6f83e9068557d09a0de7a0b034be9c63dbeb959b6'


def instrument(kit):
    harness(kit)
    shutil.copyfile(HERE / 'telemetry.h', kit / 'telemetry.h')
    path = kit / 'kit.cc'
    anchor = '    if(!std::strcmp(name,"vkCreateShaderModule"))return PFN_vkVoidFunction(observed);'
    source = change(path.read_text(), '#include "observe.h"', '#include "observe.h"\n#include "telemetry.h"')
    source = change(source, anchor, anchor + '''
    if(!std::strcmp(name,"vkCreateBuffer"))return PFN_vkVoidFunction(observe_buffer);
    if(!std::strcmp(name,"vkCmdPushConstants"))return PFN_vkVoidFunction(observe_decision);''')
    path.write_text(change(source, '    submit(fg);', '    submit(fg);\n    record_decision();'))
    stream = (HERE.parent.parent / 'stream.h').read_text()
    stream = change(stream, '''        const auto stage=args[0]==1?2u:8u;
        MUST(stages[arm]&stage);''', '')
    stream = change(stream, '''    for(arm=0;arm<count && std::strcmp(argv[1],labels[arm]);++arm){}
    MUST(arm<count);''', '    MUST(!std::strcmp(argv[1],"control"));')
    (kit / 'compare.h').write_text(stream)


def prepare(host, dd, out):
    require(not any(out.is_relative_to(p) for p in (host, dd, HERE)), 'separate output')
    kit = out / 'kit'
    lib = host / 'current/plain/libzerofg.a'
    signed(lib, PIN)
    instrument(kit)
    flags = ['-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release', f'-DSTENCIL_SOURCE={kit}', f'-DDD_DIR={dd}',
             f'-DFG_DIR={host}/trial', f'-DFAST_LIB={lib}']
    for cmd in (['-S', HERE.parents[2], '-B', out / 'replay', *flags],
                ['--build', out / 'replay', '--parallel', os.environ.get('THOR_JOBS', '1')]):
        subprocess.run(['cmake', *cmd], check=True, stdout=sys.stderr)


def station(folder, recipe, cache, manifest, select):
    rows = []
    with renderer(folder / 'replay/fg-1080', 'control', CANDIDATE) as generate:
        for row, a, b, targets in packets(recipe, cache, manifest):
            if select and row['camera'] != 'cut':
                continue
            frames = generate(a, b, row['slot'] == 0, len(targets))
            rows.append(dict(id=row['id'], change=row['change'], label=row['camera'], left=row['left'],
                             right=row['right'], phases=len(targets), output=sha(frames)))
    return rows


def correlate(sums):
    a, b, aa, bb, ab, count = sums
    n = max(1, count)
    x, y = a/n, b/n
    sx, sy = math.sqrt(max(0., aa/n-x*x)), math.sqrt(max(0., bb/n-y*y))
    corr = (ab/n-x*y)/(sx*sy) if sx*sy > 1. else float(max(sx, sy) <= 4.)
    return corr, x, y, sx, sy


def decode(raw):
    require(len(raw) == 31 and raw[28] in (0, 1) and raw[30] in (0, 1), 'decision format')
    corr, a, b, sx, sy = correlate(raw[8:14])
    n = raw[13]
    lit = correlate(raw[16:22])[0]
    flow = correlate((raw[8], raw[6], raw[10], raw[7], raw[15], n))[0]
    require(abs((raw[29]-1001)*.001-corr) <= .002, 'different retained correlation')
    return dict(cut=raw[28], fresh=raw[30], points=n, corr=corr, recorded=(raw[29]-1001)*.001,
                prior=(raw[27]-1001)*.001 if raw[27] else None, lit=raw[21]/n, lit_corr=lit,
                flow=flow, dark=raw[22]/n, matches=raw[23]/n, support=raw[24]/n,
                ambiguous=raw[25], cost=((~raw[5] & 0xffffffff) >> 10)/256 if raw[5] else None,
                shift=abs(a-b)+abs(sx-sy), mean_delta=abs(a-b), contrast=.5*(sx+sy), mad=raw[26]/n)


def read_log(path):
    lines = path.read_text().splitlines()
    require(not any('SYNC-' in line or 'VUID-' in line or 'Validation Error' in line for line in lines),
            'Vulkan validation failed')
    return [decode(tuple(map(int, line[9:].split(',')))) for line in lines if line.startswith('decision=')]


def review(log, rows):
    evidence = list({**row, **metrics} for row, metrics in zip(rows, read_log(log), strict=True))
    require(evidence, 'empty replay')
    writer = csv.DictWriter(sys.stdout, fieldnames=list(evidence[0]))
    writer.writeheader()
    writer.writerows(evidence)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    actions = parser.add_subparsers(required=True, dest='action')
    for mode, fields in [('prepare', ('host', 'dd', 'out')), ('station', ('folder', 'recipe', 'cache', 'manifest')),
                         ('review', ('log', 'rows'))]:
        branch = actions.add_parser(mode)
        for name in fields:
            branch.add_argument(name, type=lambda v: Path(v).resolve())
        if mode == 'station':
            branch.add_argument('--select', action='store_true')
    args = vars(parser.parse_args())
    action = args.pop('action')
    if action == 'prepare':
        prepare(**args)
    if action == 'station':
        print(json.dumps(station(**args), indent=2))
    if action == 'review':
        review(args['log'], json.loads(args['rows'].read_bytes()))
