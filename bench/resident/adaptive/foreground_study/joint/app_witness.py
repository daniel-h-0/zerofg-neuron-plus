#!/usr/bin/env python3
"""Stage or verify ordinary inline generation through both app cache profiles. Offline only."""
import argparse
import csv
import gzip
import hashlib
import json
import math
import os
from pathlib import Path
import shutil
from statistics import median
import subprocess
import tempfile

from occluder import KINDS, compose
from score import digest, endpoints, fixture
from witness import ARMS, inspect

DEVICE = Path(__file__).resolve().parents[1] / 'device'
STAGES = ('input', 'prepare', 'search', 'plan', 'draw', 'flush')


def frames(stream, info, stride, start, length, layer):
    """Compose real endpoints only. Keep motion indexed to the fixture warm-up."""
    kind, variant = layer or (None, 0)
    variant = int(variant)
    if kind is not None and not ((kind == 'held' and variant == 0) or
                                 (kind in KINDS and variant in (0, 1))):
        raise ValueError('invalid layer kind or variant')
    stream.seek(start * stride)
    for t in range(start, start+length+1):
        if kind != 'held' or t == start:
            data = stream.read(stride)
            if len(data) != stride:
                raise ValueError('short input')
        if kind in KINDS:
            import numpy as np

            h, rate = info['height'], info['rate']
            frame = np.frombuffer(data, dtype='u1').reshape(h, h*16//9, 4)
            image, _ = compose(frame, (t-info['warm'])*rate, rate, kind, variant)
            data = image.tobytes()
        yield data


def pack(path, height, clips):
    if not 1 <= len(clips) <= 12:
        raise ValueError('expected one to twelve source intervals')
    stride = height*(height*16//9)*4
    cases = {}
    with path.open('xb') as raw, gzip.GzipFile(fileobj=raw, filename='', mode='wb',
                                             compresslevel=1, mtime=0) as out:
        out.write(b'AGF1'+bytes([len(clips)]))
        for source, colors, gap, start, length, *layer in clips:
            gap, start, length = map(int, (gap, start, length))
            info = fixture(Path(source))
            pixels, meta = endpoints(Path(colors), Path(source), info, None)
            if (info['height'] != height or not 1 <= info['fps'] <= 240 or gap not in (2, 3, 4) or
                    not 1 <= length <= 12 or not info['warm'] <= start < info['frames']-length or
                    meta['coverage']['corrections'] != info['frames']):
                raise ValueError('invalid source interval or incomplete coverage')
            out.write(bytes([info['fps'], gap, length]))
            name = info['scene']
            if layer:
                name += f'_{layer[0]}_{int(layer[1])}'
            with pixels.open('rb') as stream:
                sequence = frames(stream, info, stride, start, length, layer)
                a = next(sequence)
                out.write(a)
                for i, b in enumerate(sequence):
                    out.write(b)
                    key = f'pair_{len(cases)}_{gap}'
                    cases[key] = dict(clip=name, seed=info['seed'], start=start+i, gap=gap,
                                      fps=info['fps'], input=meta, continued=i != 0,
                                      endpoints_sha256=hashlib.sha256(a+b).hexdigest())
                    a = b
    return cases


def build(root, kit, arm, engine, workers, arch, cases):
    resident = engine / 'bench/resident'
    link = resident / 'present/link'
    scratch = root.parent / arm
    scratch.mkdir()
    ndk = Path(os.environ['ANDROID_NDK_HOME']) / 'toolchains/llvm/prebuilt/linux-x86_64/bin'
    subprocess.run(['bash', link / 'build_inline.sh', scratch, 'timing'], check=True)
    probe = scratch / 'probe'
    subprocess.run([ndk / 'aarch64-linux-android33-clang++', '-std=c++20', '-Wall', '-Wextra',
                    '-Werror', '-O2', '-fPIE', '-DRESIDENT_HOST_ONLY', '-DZFN_PAIR_TIMING',
                    '-I', link, DEVICE / 'replay.cpp', scratch / 'timing/libzfn.a',
                    '-pie', '-static-libstdc++', '-landroid', '-llog', '-lz', '-o', probe], check=True)
    if (kit / 'probe').exists():
        if digest(probe) != digest(kit / 'probe'):
            raise ValueError('use two builds with identical inline client code')
    else:
        shutil.copy(probe, kit)
    compiler = [DEVICE / 'reference.sh', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                '-Wno-unused-function', '-I', resident / 'adaptive', '-I', link]
    guard = scratch / 'guard'
    subprocess.run([*compiler, '-DRESIDENT_HEIGHT=720', DEVICE / 'check_projection.cpp',
                    '-o', guard], check=True)
    subprocess.run([guard], check=True)
    for h, rows in cases.items():
        folder = kit / h / arm
        folder.mkdir()
        shutil.copy(workers / ('owner'+h), folder / 'owner')
        shutil.copy(workers / arch / h / 'libresident_skel.so', folder)
        exe = scratch / 'host'
        subprocess.run([*compiler, '-DRESIDENT_HEIGHT='+h, DEVICE / 'replay.cpp',
                        '-lz', '-o', exe], check=True)
        log = root / 'host' / (arm+'-'+h+'.log')
        with log.open('x') as out:
            subprocess.run([exe, h, arm, 'host', '0', '1', '--sequence', folder.parent / 'sequence.gz'],
                           stdout=out, check=True)
        for row in log.read_text().splitlines():
            fields = row.split()
            if fields[:3] != ['frame', arm, h]:
                continue
            key, split, phase, crc = fields[3:]
            values = rows[key].setdefault(arm, [])
            if split != '0' or int(phase) != len(values)+1:
                raise ValueError('unexpected host phase')
            values.append(crc)
        if any(len(row.get(arm, [])) != row['gap']-1 for row in rows.values()):
            raise ValueError('incomplete host output')


def write_expected(root, cases):
    """Bind the private host expectations to the transferable kit's manifest."""
    path = root / 'expected.json'
    path.write_text(json.dumps(cases, indent=2)+'\n')
    pin = digest(path)
    (root / 'kit' / 'expected.json.sha256').write_text(f'{pin}  expected.json\n')
    return pin


def read_expected(path, pin=None):
    data = path.read_bytes()
    actual = hashlib.sha256(data).hexdigest()
    seal = path.parent / 'kit' / 'expected.json.sha256'
    if pin is not None and pin != actual:
        raise ValueError('expected.json differs from supplied SHA-256')
    if path.name == 'expected.json' and seal.exists() and seal.read_text().split() != [actual, path.name]:
        raise ValueError('expected.json differs from kit')
    return json.loads(data)


def stage(args):
    target = args.output.absolute()
    if target.exists() or target.is_symlink():
        raise FileExistsError(target)
    groups = {}
    for clip in args.stream:
        h = json.loads((Path(clip[0]) / 'manifest.json').read_text())['height']
        if h not in (720, 1080):
            raise ValueError('unsupported height')
        groups.setdefault(str(h), []).append(clip)
    with tempfile.TemporaryDirectory(dir=target.parent) as scratch:
        root = Path(scratch) / 'stage'
        kit = root / 'kit'
        kit.mkdir(parents=True)
        (root / 'host').mkdir()
        shutil.copy(DEVICE / 'run.sh', kit)
        cases = {}
        for h, streams in groups.items():
            (kit / h).mkdir()
            cases[h] = pack(kit / h / 'sequence.gz', int(h), streams)
        for arm in ARMS:
            build(root, kit, arm, *getattr(args, arm), args.arch, cases)
        inspect(cases, (root / 'host').glob('*.log'), host=True)
        pin = write_expected(root, cases)
        files = [p for p in sorted(kit.rglob('*')) if p.is_file()]
        manifest = kit / 'SHA256SUMS'
        manifest.write_text(''.join(f'{digest(p)}  {p.relative_to(kit)}\n' for p in files))
        subprocess.run(['sha256sum', '--quiet', '-c', manifest.name], cwd=kit, check=True)
        print('SHA256SUMS sha256', digest(manifest))
        print('expected.json sha256', pin)
        root.rename(target)


def check(cases, logs, repetitions):
    details = {}
    for log in logs:
        for line in log.read_text(errors='replace').splitlines():
            fields = line.split()
            if fields[:1] != ['detail']:
                continue
            _, arm, h, key, lease, rep, elapsed, *stages = fields
            ident = (int(lease), arm, h, key, int(rep))
            ticks = list(map(int, stages))
            if ident in details or len(ticks) != 6 or min(ticks) < 0:
                raise ValueError('duplicate or invalid stage durations')
            details[ident] = int(elapsed), ticks
    result = []
    for lease, profile in enumerate(('default', 'pair')):
        samples, last = inspect(cases, logs, prefix='pair_' if lease else '', emit=lambda *args: None)
        for idx, (rt, owner, _) in samples.items():
            arm, h, key, rep = idx
            info = cases[h][key]
            measured = details.pop((lease, *idx), None)
            if not measured or measured[0] < rt or sum(measured[1]) != last[idx]:
                raise ValueError('duration or stage mismatch')
            ns, ticks = measured
            result.append(dict(arm=arm, height=int(h), cache=profile, pair=key, start=info['start'],
                               fps=info['fps'], gap=info['gap'], continued=info['continued'],
                               repetition=rep, call_ms=ns/1e6, trip_ms=rt/1e6, owner_ms=owner/1e6,
                               **{k+'_ticks': v for k, v in zip(STAGES, ticks)}))
    if details or not result or not 1 <= repetitions <= 50 or any(r['repetition'] > repetitions for r in result):
        raise ValueError('unexpected timing records')
    if len(result) != 4 * sum(map(len, cases.values())) * repetitions:
        raise ValueError('missing repetitions')
    return result


def available(period, reserve_ms):
    if not 0 <= reserve_ms < period:
        raise ValueError('reserve must be finite, nonnegative and shorter than each input period')
    return period - reserve_ms


def paired(cases, rows, reserve_ms=0):
    """Compare repeated calls on identical inputs after check() verifies both arms."""
    groups = {}
    for row in rows:
        key = row['height'], row['cache'], row['pair']
        groups.setdefault(key, {}).setdefault(row['arm'], []).append(row)
    result = []
    for (height, cache, key), arms in sorted(groups.items()):
        case = cases[str(height)][key]
        period = 1000 / case['fps']
        changed = sum(a != b for a, b in zip(case['prior'], case['candidate'], strict=True))
        item = dict(height=height, cache=cache, pair=key, clip=case.get('clip', ''),
                    start=case['start'], continued=case['continued'], fps=case['fps'], gap=case['gap'],
                    period_ms=period, samples=len(arms['prior']), changed_phases=changed,
                    prior_cut=case['prior_cut'], candidate_cut=case['candidate_cut'])
        if reserve_ms:
            item.update(reserve_ms=reserve_ms, available_ms=available(period, reserve_ms))
        for arm in ARMS:
            group = arms[arm]
            calls = sorted(row['call_ms'] for row in group)
            item[arm+'_call_ms'] = median(calls)
            item[arm+'_peak_ms'] = calls[-1]
            item[arm+'_over_period'] = sum(t > period for t in calls)
            if reserve_ms:
                item[arm+'_over_available'] = sum(t > item['available_ms'] for t in calls)
            for stage in STAGES:
                ticks = median(row[stage+'_ticks'] for row in group)
                item[f'{arm}_{stage}_ms'] = ticks / 19200
        for stage in ('call', *STAGES):
            item[f'delta_{stage}_ms'] = item[f'candidate_{stage}_ms'] - item[f'prior_{stage}_ms']
        result.append(item)
    return result


def write_table(path, rows):
    with path.open('x', newline='') as stream:
        writer = csv.DictWriter(stream, fieldnames=list(rows[0]))
        writer.writeheader()
        writer.writerows(rows)


def report(rows, reserve_ms=0):
    keys = ('height', 'fps', 'gap', 'cache', 'arm')
    groups = {}
    for row in rows:
        groups.setdefault(tuple(row[k] for k in keys), {}).setdefault(row['pair'], []).append(row['call_ms'])
    for key, pairs in sorted(groups.items()):
        samples = sorted(v for values in pairs.values() for v in values)
        limit = 1000/key[1]
        budget = available(limit, reserve_ms)
        extra = ('over', round(budget, 4), 'ms after reserving', reserve_ms, 'ms',
                 sum(v > budget for v in samples)) if reserve_ms else ()
        print(*key, 'n', len(samples), 'worst pair median, pooled p95 and max call ms',
              *(round(v, 4) for v in (max(map(median, pairs.values())),
                samples[math.ceil(len(samples)*.95)-1], samples[-1])),
              'over input period', sum(v > limit for v in samples), *extra)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest='command', required=True)
    make = sub.add_parser('stage')
    make.add_argument('output', type=Path)
    for arm in ARMS:
        make.add_argument('--'+arm, metavar=('ENGINE', 'WORKERS'), type=Path, nargs=2, required=True)
    make.add_argument('--arch', choices=['v73', 'v81'], required=True)
    make.add_argument('--stream', metavar=('SOURCE', 'ENDPOINTS', 'GAP', 'START', 'LENGTH'),
                      nargs=5, action='append')
    make.add_argument('--layer', metavar=('SOURCE', 'ENDPOINTS', 'GAP', 'START', 'LENGTH',
                                          'KIND', 'VARIANT'), nargs=7, action='append', dest='stream',
                      help='compose one of '+', '.join(KINDS)+' or repeat the first endpoint (held 0)')
    verify = sub.add_parser('check')
    verify.add_argument('expected', type=Path)
    verify.add_argument('logs', type=Path, nargs='+')
    verify.add_argument('--samples', type=int, required=True)
    verify.add_argument('--csv', type=Path)
    verify.add_argument('--pairs', type=Path, help='write per-pair timing and CRC differences')
    verify.add_argument('--reserve-ms', type=float, default=0,
                        help='also count calls that leave less than this much of each source interval')
    verify.add_argument('--expected-sha256', help='reject a different private host expectation file')
    args = parser.parse_args()
    if args.command == 'stage':
        if not args.stream:
            make.error('provide at least one --stream or --layer')
        stage(args)
    else:
        cases = read_expected(args.expected, args.expected_sha256)
        for group in cases.values():
            for case in group.values():
                available(1000 / case['fps'], args.reserve_ms)
        result = check(cases, args.logs, args.samples)
        if args.csv:
            write_table(args.csv, result)
        if args.pairs:
            write_table(args.pairs, paired(cases, result, args.reserve_ms))
        report(result, args.reserve_ms)
