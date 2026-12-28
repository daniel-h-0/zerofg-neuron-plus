#!/usr/bin/env python3
"""Stage selected host-scored pairs for the existing mode 70 shell client. Offline only."""
import argparse
import gzip
import json
from pathlib import Path
from statistics import median
import shutil
import subprocess
import tempfile

from render import digest

ARMS = ('prior', 'candidate')


def pack(path, height, requests):
    if not 1 <= len(requests) <= 12:
        raise ValueError('choose one to twelve pairs per resolution')
    size = height*(height*16//9)*4
    cases = {}
    with path.open('xb') as out, gzip.GzipFile(fileobj=out, filename='', mode='wb',
                                               compresslevel=1, mtime=0) as packed:
        packed.write(b'JFG2'+bytes([len(requests)]))
        for index, (report, folder, raw_gap, raw_start) in enumerate(requests):
            root, pair, gap = Path(report), int(raw_start), int(raw_gap)
            src = Path(folder) / 'real.rgba'
            result = json.loads((root / 'info.json').read_text())
            info = result['fixture']
            reverse = result.get('reverse', False)
            sha256 = digest(src)
            if (info['height'] != height or gap not in result['gaps'] or not 1 <= info['fps'] <= 240 or
                    not info['warm'] <= pair < info['frames']-1 or
                    src.stat().st_size != size*info['frames']):
                raise ValueError('invalid witness pair')
            name = f'pair_{index}_{gap}'
            case = dict(scene=info['scene'], height=height, seed=info['seed'], fps=info['fps'],
                        gap=gap, pair=pair, reverse=reverse, real_sha256=sha256, score_sha256=digest(root / 'info.json'))
            for arm, which in zip(ARMS, ('before', 'after')):
                result_arm = result[which]
                if result_arm['worker']['driver'] != 'neuron':
                    raise ValueError('expected a host mode 70 generator')
                source = result_arm['input']
                if source['coverage']['corrections'] != info['frames']:
                    raise ValueError('incomplete grid correction coverage')
                case[arm+'_worker'] = result_arm['worker']
                case[arm+'_input'] = source
                if source['real_sha256'] != sha256:
                    raise ValueError('expected identical scored endpoints on both workers')
                crcs = result_arm['crc32'][str(gap)]
                if len(crcs) != (info['frames']-1)*(gap-1):
                    raise ValueError('unexpected phase count')
                case[arm] = crcs[pair*(gap-1):(pair+1)*(gap-1)]
                if reverse:
                    case[arm].reverse()
            cases[name] = case
            with src.open('rb') as images:
                images.seek(pair*size)
                data = images.read(2*size)
                if len(data) != 2*size:
                    raise ValueError('truncated witness pair')
                packed.write(bytes([gap, info['fps']]))
                packed.write(data[size:]+data[:size] if reverse else data)
    return cases


def inspect(cases, files, host=False, progressive=False, *, prefix="", emit=print):
    expected = {(arm, height, key, i+1): crc for height, selection in cases.items()
                for key, record in selection.items() for arm in ARMS
                for i, crc in enumerate(record[arm])}
    actual, decision, completed, samples = {}, {}, {}, {}
    released, leading, stages, final = {}, {}, {}, {}

    def add(table, key, value):
        if key in table:
            raise ValueError(f'duplicate {key!r}')
        table[key] = value

    for file in files:
        for line in file.read_text(errors='replace').splitlines():
            fields = line.split()
            if len(fields) < 4 or fields[1] not in ARMS or fields[2] not in cases:
                continue
            tag, arm, height, *values = fields
            if not tag.startswith(prefix):
                continue
            tag = tag[len(prefix):]
            if tag == 'complete':
                add(completed, (arm, height), int(values[0]))
            elif tag == 'decision':
                key, cut = values
                add(decision, (arm, height, key), int(cut))
            elif tag == 'frame':
                key, split, phase, crc = values
                if split != '0':
                    raise ValueError('unexpected split')
                add(actual, (arm, height, key, int(phase)), crc)
            elif tag == 'early':
                key, split, phase, crc = values
                if split != '1':
                    raise ValueError('invalid progressive frame')
                add(released, (arm, height, key, int(phase)), crc)
            elif tag == 'leading':
                key, rep, rt, service, ready, *extra = values
                if not (0 < int(service) <= int(rt) and 0 < int(ready) < int(rt)):
                    raise ValueError('invalid progressive release timing')
                # Earlier instrumented clients include a first-owner time
                # and two sets of six stage stamps. No wire change needed.
                if extra and (len(extra) != 13 or not 0 < int(extra[0]) <= int(ready)):
                    raise ValueError('invalid leading detail')
                add(leading, (arm, height, key, int(rep)), (int(ready), int(rt)))
            elif tag == 'stages':
                key, rep, *ticks = values
                ticks = list(map(int, ticks))
                if len(ticks) != 6 or min(ticks) < 0 or ticks != sorted(ticks):
                    raise ValueError('invalid stage stamps')
                add(stages, (arm, height, key, int(rep)), ticks[-1])
            elif tag == 'time':
                key, split, rep, rt, service, lead, mark, cut = values
                if split != '0' or int(lead) or not 0 < int(service) <= int(rt):
                    raise ValueError('unexpected timing')
                add(samples, (arm, height, key, int(rep)), (int(rt), int(service), int(cut)))
                add(final, (arm, height, key, int(rep)), int(mark))
    if progressive:
        multi = {k[:3] for k in expected if k[-1] > 1}
        if released != {k: v for k, v in expected.items() if k[:3] in multi}:
            raise ValueError('missing or wrong progressive frame')
        if stages != final or set(leading) != {k for k in samples if k[:3] in multi}:
            raise ValueError('incomplete progressive timings')
    if actual != expected:
        mismatch = set(actual.items()) ^ set(expected.items())
        raise ValueError(f'wrong output frames or checksums {sorted(mismatch)[:12]!r}')
    if completed != {(arm, height):0 for height in cases for arm in ARMS}:
        raise ValueError('missing or failed witness run')
    if set(decision) != {key[:3] for key in expected} or set(decision.values()) - {0, 1}:
        raise ValueError('missing or invalid cut decision')
    for (arm, height, key), cut in decision.items():
        case = cases[height][key]
        if host and arm+'_cut' not in case:
            case[arm+'_cut'] = cut
        elif case.get(arm+'_cut') != cut:
            raise ValueError('edit decision differs from the host replay')
    if not host:
        count = max((key[-1] for key in samples), default=0)
        if not 1 <= count <= 50 or set(samples) != {(*k,i) for k in decision for i in range(1,count+1)}:
            raise ValueError('missing timing sample')
        for key in sorted(decision):
            rows = [samples[(*key,i)] for i in range(1,count+1)]
            if any(r[2] != decision[key] for r in rows):
                raise ValueError('inconsistent edit decision')
            emit(*key, 'cut', decision[key], 'n', count, 'roundtrip and owner ms',
                  *(round(median(r[i] for r in rows)/1e6, 4) for i in (0, 1)))
    elif samples:
        raise ValueError('did not expect timings in the host check')
    if progressive:
        for key in sorted({k[:3] for k in leading}):
            pairs = [v for k, v in leading.items() if k[:3] == key]
            emit(*key, 'progressive first and final ms',
                  *(round(median(v[i] for v in pairs)/1e6, 4) for i in (0, 1)))
        emit('verified', len(released), 'progressive phase CRCs')
    emit('verified', len(expected), 'complete phase CRCs against the scored sequences')
    return samples, final


def stage(source, output, requests, progressive=False):
    if output.exists() or output.is_symlink():
        raise FileExistsError(output)
    selection = {}
    for entry in requests:
        h = json.loads((Path(entry[0]) / 'info.json').read_text())['fixture']['height']
        if h not in (720, 1080):
            raise ValueError('unsupported height')
        selection.setdefault(str(h), []).append(entry)
    old = source / 'kit'
    subprocess.run(['sha256sum', '--quiet', '-c', 'SHA256SUMS'], cwd=old, check=True)
    with tempfile.TemporaryDirectory(dir=output.parent.absolute()) as name:
        root = Path(name) / 'stage'
        kit, logs = root / 'kit', root / 'host'
        kit.mkdir(parents=True)
        logs.mkdir()
        for file in ('run.sh', 'probe'):
            shutil.copy(old / file, kit)
        result = {}
        for h, items in selection.items():
            (kit / h).mkdir()
            data = kit / h / 'sequence.gz'
            result[h] = pack(data, int(h), items)
            for arm in ARMS:
                (kit / h / arm).mkdir()
                for file in ('owner', 'libresident_skel.so'):
                    shutil.copy(old / h / arm / file, kit / h / arm)
                with (logs / f'{arm}-{h}.log').open('x') as dst:
                    subprocess.run([source / 'host' / f'{arm}-{h}', h, arm, 'host', '0', '1',
                                    '--sequence-progressive' if progressive else '--sequence', data],
                                   stdout=dst, check=True)
        inspect(result, logs.glob('*.log'), host=True, progressive=progressive)
        (root / 'expected.json').write_text(json.dumps(result, indent=2)+'\n')
        entries = ''.join(f'{digest(path)}  {path.relative_to(kit)}\n'
                          for path in sorted(kit.rglob('*')) if path.is_file())
        (kit / 'SHA256SUMS').write_text(entries)
        print('SHA256SUMS sha256', digest(kit / 'SHA256SUMS'))
        root.rename(output)


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    options = p.add_subparsers(dest='cmd', required=True)
    build = options.add_parser('stage')
    build.add_argument('source', type=Path, help='device/build.sh output including sibling host and kit')
    build.add_argument('output', type=Path)
    build.add_argument('--pair', metavar=('REPORT', 'ENDPOINTS', 'GAP', 'START'),
                       action='append', nargs=4, required=True)
    check = options.add_parser('check')
    check.add_argument('expected', type=Path)
    check.add_argument('logs', type=Path, nargs='+')
    check.add_argument('--host', action='store_true')
    for command in (build, check):
        command.add_argument('--progressive', action='store_true',
                             help='also require split delivery of multi-output requests')
    args = p.parse_args()
    if args.cmd == 'stage':
        stage(args.source, args.output, args.pair, args.progressive)
    else:
        inspect(json.loads(args.expected.read_text()), args.logs, host=args.host, progressive=args.progressive)
