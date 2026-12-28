"""Compare the ordered API payloads and all rendering outputs on local software Vulkan."""
import argparse
import csv
import hashlib
import json
from pathlib import Path

from pool_probe import HERE, pins, require
from quiet_host import launch


def digest(data):
    return hashlib.sha256(data).hexdigest()


def capture(out, program, case):
    flags = {'PACKED_CROP': '1'} if case == 'packed' else {'BAD_CROP': '1'} if case == 'invalid' else {}
    out.mkdir()
    output = out / 'measure'
    launch(program, out, output, 1, **flags)
    stream = (out / 'bindings').read_bytes()
    messages = output.with_suffix('.err').read_text().splitlines()
    require(messages[0].startswith('driver=13 ') and messages[-1].startswith('saved='), 'driver or cache')
    require(all(line.startswith('bind ') for line in messages[1:-1]), 'unexpected diagnostic')
    calls = [int(line.split()[1]) for line in messages[1:-1]]
    require(sum(calls) == len(stream.splitlines()), 'trace length')
    with output.with_suffix('.csv').open() as handle:
        values = list(csv.DictReader(handle))
    if case == 'invalid':
        require(len(values) == 1 and values[0]['pid'] == 'unsupported', 'unsupported crop')
        rows = ['unsupported']
    else:
        fields = ('mode', 'frame', 'factor', 'setup_n', 'compile_n', 'crc')
        rows = [tuple(r[k] for k in fields) for r in values]
        require(len(rows) == 5, 'expected five frames')
    return stream, rows, calls


def compare(root, mode, h, case):
    captures = []
    for arm in ('one', 'many'):
        folder = root / f'batch-{arm}-{mode}'
        program = folder / f'replay/fg-{h}'
        captures.append(capture(folder / f'{h}-{case}', program, case))
    (a, baseline, one), (b, result, many) = captures
    require(a == b and baseline == result, 'changed descriptor stream or frame')
    require(max(one) == 1 and max(many) == 24 and min(many) > 0, 'batch bounds')
    return dict(mode=mode, h=h, case=case, sha256=digest(a), writes=len(one), calls=len(many),
                rows=len(result), crc=digest(json.dumps(result).encode()))


def audit(root):
    pins()
    rows = []
    for mode in ('normal', 'halo', 'crop'):
        for height in (720, 1080):
            cases = ('plain',) if mode == 'normal' else ('plain', 'packed', 'invalid')
            for case in cases:
                rows.append(compare(root, mode, height, case))
    require(rows == json.loads((HERE / 'quiet-traces.json').read_text()), 'pre-camera control evidence')
    return rows


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    print(json.dumps(audit(parser.parse_args().root), indent=2))
