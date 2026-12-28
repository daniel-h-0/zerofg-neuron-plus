"""Recover the offscreen stencil packets from a local EV4 60 Hz comparison."""
import argparse
import gzip
import hashlib
import json
from pathlib import Path
import tempfile

HERE = Path(__file__).resolve().parent
EVIDENCE = HERE / 'evidence'
RECEIPT = 'f990d55fe2a03e042a1e627fbf3aa2702b61c28a183ded4cfe313fe7075ea608'


def digest(path):
    with path.open('rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


def receipt():
    path = EVIDENCE / 'receipt.json'
    if digest(path) != RECEIPT:
        raise ValueError('Unexpected study receipt')
    data = json.loads(path.read_bytes())
    if digest(EVIDENCE / 'payload.sha256') != data['payload']:
        raise ValueError('Unexpected payload pin')
    for name, fingerprint in data['sources'].items():
        if digest(HERE / name) != fingerprint:
            raise ValueError('Unexpected study source ' + name)
    return data


def packet(root, target, height):
    pins = receipt()
    pixels = height * (height * 16 // 9)
    with target.open('xb') as f, gzip.GzipFile(
            filename='', fileobj=f, mode='wb', compresslevel=2, mtime=0) as packed:
        for scene in ('town', 'forest'):
            name = f'{scene}-{height}'
            pin = pins['fixture'][name]
            folder = root / name
            colors = root / (name + '-ev4')
            meta = json.loads((colors / 'info.json').read_bytes())
            if (meta['chain_sha256'] != pin['chain'] or meta['coverage'] != pin['coverage'] or
                    meta['source_sha256'] != pin['source'] or
                    digest(folder / 'manifest.json') != pin['source'] or
                    digest(colors / 'real.rgba') != pin['real'] or
                    digest(folder / 'truth.rgba') != pin['truth']):
                raise ValueError('Unexpected reconstructed capture ' + name)
            with (colors / 'real.rgba').open('rb') as real, (folder / 'truth.rgba').open('rb') as truth:
                for view in pin['frames']:
                    # Tick 34 is real 17. Odd ticks are independent withheld targets.
                    src = truth if view['tick'] % 2 else real
                    src.seek(view['offset'] * 4 * pixels)
                    rgba = src.read(pixels * 4)
                    if (len(rgba) != 4 * pixels or rgba[3::4] != b'\xff' * pixels or
                            hashlib.sha256(rgba).hexdigest() != view['rgba']):
                        raise ValueError('Frame content mismatch')
                    rgb = bytearray(3 * pixels)
                    for channel in range(3):
                        rgb[channel::3] = rgba[channel::4]
                    packed.write(rgb)


def generate(root, out):
    out.mkdir(parents=True, exist_ok=False)
    hashes = dict(row.split()[::-1] for row in (EVIDENCE / 'payload.sha256').read_text().splitlines())
    with tempfile.TemporaryDirectory(dir=out) as folder:
        for height in (720, 1080):
            temp = Path(folder) / f'clip-{height}.gz'
            packet(root, temp, height)
            if digest(temp) != hashes[temp.name]:
                raise ValueError('Packet differs from measured gzip stream ' + temp.name)
        for temp in Path(folder).iterdir():
            temp.rename(out / temp.name)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('pace267', type=Path)
    parser.add_argument('destination', type=Path)
    args = parser.parse_args()
    generate(args.pace267, args.destination)
