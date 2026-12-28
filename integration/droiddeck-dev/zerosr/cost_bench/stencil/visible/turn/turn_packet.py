"""Rebuild the fixed paired device inputs from private textures and the full software run."""
import argparse
import gzip
import hashlib
import json
from pathlib import Path
import struct
import tempfile
import zlib

from cases import records, require
from device_score import PACKET

CHOICES = {
    'held': [(217, 'yaw', 4), (222, 'combined', 3), (227, 'still', 2), (227, 'edit', 2),
             (227, 'mirror_edit', 2), (242, 'combined', 2), (247, 'combined', 2)],
    'textured': [(0, 'textured', 2), (1, 'textured', 4)],
    'warm': [(0, 'warm', 3), (0, 'hard_edit', 3), (0, 'held', 3)],
}
CLIPS = {1080: '725c866461b31a1d0228ca46b9a9f1772b1e8f4a213db16b31216abecc7dbbc3',
         720: '4c610406018f7dcc1c18af8ff3204bd966e2c7b81f645c6e8b67dd020f4e468d'}


def crc(frame):
    return f'{zlib.crc32(frame):08x}'


def subset(args, source, h):
    rows = []
    target = args.out / f'clip-{h}.gz'
    with target.open('xb') as file, gzip.GzipFile(filename='', fileobj=file, mode='wb', compresslevel=2, mtime=0) as z:
        for name in (('warm',) if h == 720 else ()) + ('textured', 'held'):
            selected = {}
            for entry in source[name]:
                key = entry['seed'], entry['group'], entry['gap']
                if entry['height'] == h and key in CHOICES[name]:
                    require(key not in selected, 'duplicate selection')
                    selected[key] = entry
            require(len(selected) == len(CHOICES[name]), 'incomplete selections')
            with tempfile.TemporaryDirectory() as tmp:
                for meta, a, b, t in records(name, h, Path(tmp), args.study, args.captures, args.textures):
                    gap = len(t) + 1
                    key = meta['seed'], meta['group'], gap
                    if key not in selected:
                        continue
                    require(key == CHOICES[name][len(CHOICES[name]) - len(selected)], 'selection order')
                    expected = selected.pop(key)
                    reset = meta.get('reset', True)
                    sha = hashlib.sha256(bytes((gap, meta['seed'])))
                    for image in (a, b, t):
                        sha.update(image)
                    require(sha.hexdigest() == expected['packet'], 'source pins')
                    require(reset or rows[-1]['b'] == crc(a), 'history discontinuity')
                    current = dict(digest=expected['control'], scores=expected['scores']['control'])
                    arc = dict(digest=expected['trial'], scores=expected['scores']['trial'])
                    row = dict(meta, id=len(rows), height=h, set=name, gap=gap, reset=reset,
                               cut=expected['cut'], changed=expected['changed'], a=crc(a), b=crc(b),
                               target=[crc(x) for x in t], packet=expected['packet'], current=current, arc=arc)
                    z.write(struct.pack('<III', len(rows), gap, reset))
                    for frame in (a, b, *t):
                        z.write(frame)
                    rows.append(row)
                    if not selected:
                        break
                require(not selected, 'missing pairs')
    require(hashlib.sha256(target.read_bytes()).hexdigest() == CLIPS[h], 'compressed packet changed')
    return rows


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for param in ('rows', 'study', 'captures', 'textures', 'out'):
        parser.add_argument(param, type=lambda p: Path(p).resolve())
    args = parser.parse_args()
    source = json.loads(args.rows.read_bytes())
    args.out.mkdir()
    results = {h: subset(args, source, h) for h in sorted(CLIPS)}
    raw = (json.dumps(results, indent=2) + '\n').encode()
    require(hashlib.sha256(raw).hexdigest() == PACKET, 'changed packet manifest')
    (args.out / 'arc3-packet.json').write_bytes(raw)
