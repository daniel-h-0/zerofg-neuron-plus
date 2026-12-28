#!/usr/bin/env python3
"""Feed only the observed inputs and their phase labels to a Zero host replay."""
import argparse
import json
from pathlib import Path
import subprocess
import tempfile

from render import digest, ticks


def fixture(root):
    info = json.loads((root / 'manifest.json').read_text())
    h, count, warm, rate = (info[k] for k in ('height', 'frames', 'warm', 'rate'))
    if (h not in (720, 1080) or rate not in (2, 3, 4, 12) or not 0 <= warm < count-1 <= 127
            or info['ticks'] != ticks(count, warm, rate)):
        raise ValueError('unexpected reference cadence')
    m = len(info['ticks'])*h*(h*16//9)
    iw, ih = map(int, info['size'].split('x'))
    for file, length in {'truth.rgba': 4*m, 'id.bin': m, 'coverage.r8': m,
                         'in.rgba': 4*count*iw*ih, 'labels.txt': None}.items():
        data = root / file
        if (length and data.stat().st_size != length) or info['sha256'][file] != digest(data):
            raise ValueError('unexpected input bytes '+file)
    return info


def check_order(labels, trace, jitter):
    rows = [s.split() for s in trace.splitlines()]
    if [r[:2] for r in rows] != [s.split()[:2] for s in labels.splitlines()]:
        raise ValueError('wrong source frame or phase order')
    if jitter:
        for i, row in enumerate(rows[13:], 13):
            if len(row) != 8:
                raise ValueError(f'missing phase lock at frame {i}')
            a, b = map(int, row[5:7])
            if not 0 <= a < 4 or not 0 <= b < 4 or (a+b) % 4:
                raise ValueError(f'wrong phase rotation at frame {i}')


def coverage(trace, errors, frames, jitter):
    rows = trace.splitlines()
    if len(rows) != frames or any(len(row.split()) < 4 for row in rows):
        raise ValueError('incomplete frame counters')
    locks = [int(row.split()[3]) for row in rows]
    if any(value < 0 or value > i+1 for i, value in enumerate(locks)):
        raise ValueError('invalid lock count')
    begin = [0, *locks[:-1]]
    if any(a-b not in (0, 1) for a, b in zip(locks, begin)):
        raise ValueError('non-consecutive lock counters')
    if jitter:
        if any(locks[i] != locks[i-1]+1 for i in range(13, frames)):
            raise ValueError('temporal lock missing from scored interval')
    elif locks[-1]:
        raise ValueError('unexpected temporal lock on centered input')
    key = 'Grid dispatches or matched responses: '
    if [line for line in errors.splitlines() if line.startswith(key)] != [key+str(frames)]:
        raise ValueError('incomplete correction coverage')
    return dict(locks=locks[-1], corrections=frames, frames=frames)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('source', type=Path)
    p.add_argument('chain', type=Path)
    p.add_argument('output', type=Path)
    p.add_argument('--sharp', type=float, choices=[0, .2], default=0)
    args = p.parse_args()
    root, chain, folder = args.source.resolve(), args.chain.resolve(strict=True), args.output.absolute()
    if folder.exists() or folder.is_symlink():
        raise FileExistsError(folder)
    info = fixture(root)
    h = info['height']
    jitter = info['pattern'] == 'rgss'
    with tempfile.TemporaryDirectory(dir=folder.parent) as work:
        stage = Path(work) / 'chain'
        stage.mkdir()
        dst = stage / 'real.rgba'
        cadence = max(1, int(1000/info['fps']+.5))
        binary = digest(chain)
        flags = [f"size={info['size']}", f'out={h*16//9}x{h}', f'temporal={int(jitter)}',
                 'grid=any', f'sharp={args.sharp:g}', f'ms={cadence}']
        result = subprocess.run([chain, root / 'in.rgba', root / 'labels.txt', dst, *flags],
                                capture_output=True, check=True, text=True, cwd=work)
        if binary != digest(chain):
            raise ValueError('chain binary changed during replay')
        counts = coverage(result.stdout, result.stderr, info['frames'], jitter)
        check_order((root / 'labels.txt').read_text(), result.stdout, jitter)
        if dst.stat().st_size != info['frames']*h*(h*16//9)*4:
            raise ValueError('unexpected chain output length')
        (stage / 'trace.txt').write_text(result.stdout)
        report = dict(flags=flags, chain_sha256=binary, real_sha256=digest(dst),
                      coverage=counts, trace_sha256=digest(stage / 'trace.txt'),
                      source_sha256=digest(root / 'manifest.json'))
        (stage / 'info.json').write_text(json.dumps(report, indent=2)+'\n')
        stage.rename(folder)
        print('verified phase lock and order', counts, report['real_sha256'])


if __name__ == '__main__':
    main()
