#!/usr/bin/env python3
"""Measure two frame generators on the same withheld targets after SR or ideal endpoints."""
import argparse
import csv
import io
from itertools import groupby
import json
import os
from pathlib import Path
import subprocess
import tempfile
import zlib

from reconstruct import fixture
from render import digest

HERE = Path(__file__).resolve().parent
COLUMNS = ('gap,start,phase,zone,pixels,changed,e0,e1,q0,q1,severe0,severe1,fixed,added,'
           'scaled_residual0,scaled_residual1,best_tile,worst_tile,x,y')


def schedule(info, gap):
    count, rate = info['frames'], info['rate']
    if gap not in (2, 3, 4) or rate % gap:
        raise ValueError('no matching withheld reference ticks')
    index = {tick: i for i, tick in enumerate(info['ticks'])}
    for t in range(info['warm'], count):
        left = index[t * rate]
        yield (t, 0, left, left, left)
        if t < count-1:
            for phase in range(1, gap):
                target = index[t * rate + phase*rate//gap]
                yield (t, phase, target, left, index[(t+1)*rate])


def endpoints(folder, root, info, work):
    h, count = info['height'], info['frames']
    frame = h*(h*16//9)*4
    if folder:
        path = (folder / 'real.rgba').resolve(strict=True)
        meta = json.loads((folder / 'info.json').read_text())
        if (meta['source_sha256'] != digest(root / 'manifest.json') or
                path.stat().st_size != count*frame or meta['real_sha256'] != digest(path)):
            raise ValueError('endpoint source or content mismatch')
        return path, meta
    path = work / 'ideal.rgba'
    if not path.exists():
        with (root / 'truth.rgba').open('rb') as src, path.open('xb') as dst:
            for k, tick in enumerate(info['ticks']):
                if tick % info['rate'] == 0:
                    src.seek(frame*k)
                    dst.write(src.read(frame))
    if path.stat().st_size != count*frame:
        raise ValueError('incomplete real reference')
    return path, dict(real_sha256=digest(path), ideal=True)


def identity(exe):
    # A script may dispatch to a per-height binary. Include checked product
    # hashes whenever a build publishes them alongside the driver.
    products = exe.parent / 'PRODUCTS.sha256'
    meta = dict(driver=exe.name, driver_sha256=digest(exe))
    if products.exists():
        data = {}
        for line in products.read_text().splitlines():
            sha, name = line.split()
            if name != Path(name).name or name in data or digest(exe.parent / name) != sha:
                raise ValueError('inconsistent generator product '+name)
            data[name] = sha
        meta['products'] = data
    return meta


def backwards(path, target, frames, stride):
    with path.open('rb') as src, target.open('xb') as dst:
        for i in range(frames-1, -1, -1):
            src.seek(stride*i)
            frame = src.read(stride)
            if len(frame) != stride:
                raise ValueError('short input in reverse replay')
            dst.write(frame)


def check_hud(rows):
    fields = COLUMNS.split(',')[4:16]
    parts = ('hud_both', 'hud_one', 'hud_none')
    for key, group in groupby(rows, lambda r: (r['gap'], r['start'], r['phase'])):
        zones = {}
        for row in group:
            label = row['zone']
            if label in zones:
                raise ValueError('duplicate zone')
            zones[label] = row
        if int(key[2]) == 0:
            if any(z in zones for z in (*parts, 'vacated_hud')):
                raise ValueError('endpoint support measured on a real frame')
            continue
        for field in fields:
            total = int(zones['hud'][field]) if 'hud' in zones else 0
            if total != sum(int(zones[z][field]) for z in parts if z in zones):
                raise ValueError('inconsistent HUD coverage or metric ' + field)


def compare(root, output, before, after, first, second, gaps, reverse=False):
    if output.exists() or output.is_symlink():
        raise FileExistsError(output)
    info = fixture(root)
    second = second or first
    gaps = gaps or ([2, 3, 4] if info['rate'] == 12 else [info['rate']])
    if len(gaps) != len(set(gaps)):
        raise ValueError('duplicate multipliers')
    h, count = info['height'], info['frames']
    size = h*(h*16//9)
    with tempfile.TemporaryDirectory(dir=output.parent.resolve()) as tmp:
        work = Path(tmp)
        dest = work / 'report'
        dest.mkdir()
        tool = work / 'metrics'
        source = HERE / 'metrics.cpp'
        subprocess.run([os.environ.get('CXX', 'c++'), '-std=c++17', '-O3', '-Werror',
                        '-Wall', '-Wextra', source, '-o', tool], check=True)
        arms = []
        reversed_streams = {}
        for label, worker, real in [('before', before, first), ('after', after, second)]:
            exe = worker.resolve(strict=True)
            src, meta = endpoints(real, root, info, work)
            stream = src
            if reverse:
                if src not in reversed_streams:
                    reversed_streams[src] = work / f'{label}-reverse.rgba'
                    backwards(src, reversed_streams[src], count, size*4)
                stream = reversed_streams[src]
            arms.append((exe, src, stream, work / f'{label}.rgba',
                         dict(worker=identity(exe), input=meta, stream_sha256=digest(stream),
                              output_sha256={}, crc32={})))
        with (dest / 'targets.csv').open('x') as log:
            print(COLUMNS, file=log)
            for gap in gaps:
                entries = list(schedule(info, gap))
                cmd = [tool, str(h), str(gap), root]
                for exe, src, stream, generated, report in arms:
                    subprocess.run([exe, stream, generated, str(h), str(count), str(gap)], check=True)
                    if (generated.stat().st_size != (count-1)*(gap-1)*4*size or
                            digest(stream) != report['stream_sha256']):
                        raise ValueError('generator changed inputs or emitted incorrect frame count')
                    if reverse and digest(src) != report['input']['real_sha256']:
                        raise ValueError('original endpoint stream changed during reverse replay')
                    report['output_sha256'][gap] = digest(generated)
                    with generated.open('rb') as images:
                        report['crc32'][gap] = [f'{zlib.crc32(images.read(4*size)):08x}'
                                                for _ in range((count-1)*(gap-1))]
                    if reverse:
                        report['crc32'][gap].reverse()
                    cmd.extend((src, generated))
                cmd.append(str(count if reverse else 0))
                data = ''.join('%d %d %d %d %d\n' % item for item in entries)
                rows = subprocess.run(cmd, input=data, text=True, stdout=subprocess.PIPE, check=True).stdout
                parsed = list(csv.DictReader(io.StringIO(COLUMNS+'\n'+rows)))
                check_hud(parsed)
                actual = [(int(r['gap']), int(r['start']), int(r['phase']), int(r['pixels']))
                          for r in parsed if r['zone'] == 'all']
                if actual != [(gap, t, p, size) for t, p, *_ in entries]:
                    raise RuntimeError('missing targets or pixels')
                log.write(rows)
                for _, _, _, path, _ in arms:
                    path.unlink()
        result = dict(fixture=info, metrics_sha256=digest(source), gaps=gaps, reverse=reverse,
                      before=arms[0][-1], after=arms[1][-1])
        (dest / 'info.json').write_text(json.dumps(result, indent=2)+'\n')
        dest.rename(output)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('source', type=Path)
    p.add_argument('output', type=Path)
    p.add_argument('before', type=Path)
    p.add_argument('after', type=Path)
    p.add_argument('--endpoints', type=Path, help='reconstruct.py output, default ideal')
    p.add_argument('--alternate', type=Path, help='different after endpoint reconstruction')
    p.add_argument('--gap', type=int, choices=(2, 3, 4), nargs='+')
    p.add_argument('--reverse', action='store_true', help='reverse FG inputs, retain chronological targets')
    a = p.parse_args()
    compare(a.source, a.output, a.before, a.after, a.endpoints, a.alternate, a.gap, a.reverse)


if __name__ == '__main__':
    main()
