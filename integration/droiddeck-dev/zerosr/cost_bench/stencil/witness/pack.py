"""Pack nine unmodified frames per clip or verify the executable's own decoder."""

import argparse
import csv
import gzip
import hashlib
import json
import subprocess
import zlib
from pathlib import Path

from judge import INPUTS, ROOT

W, H = 1280, 720
REGISTRY = '7a2444717cd7f7811a42347ca262d1825c2b8e49b8bca346f66d82dc6e1f3eba'
PACKET = '6a8fb6d0c0c89183ae263c9359127398d7dbecb0bb61dde6d89c870f971acfd2'


def digest(path):
    with path.open('rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


def pack(dataset, records, out):
    """Use a new directory. A failed partial conversion can never be replayed."""
    if digest(records) != REGISTRY:
        raise ValueError('Unexpected source registry')
    clips = json.loads(records.read_bytes())['clips']
    if len(clips) != 20:
        raise ValueError('Unexpected source count')

    import numpy as np

    out.mkdir()
    manifest, packet = out / 'inputs.csv', out / 'first-nine.gz.partial'
    with (
        manifest.open('x', newline='') as entries,
        packet.open('xb') as raw,
        gzip.GzipFile(fileobj=raw, filename='', mode='wb', compresslevel=3, mtime=0) as f,
    ):
        writer = csv.writer(entries, lineterminator='\n')
        writer.writerow(['clip', 'frame', 'rgba_sha256', 'rgba_crc32'])
        for name, metadata in clips.items():
            category = 'games' if name.endswith('_r1') else 'footage'
            src = dataset / category / name / 'truth.rgba'
            if digest(src) != metadata['truth'] or src.stat().st_size != metadata['frames'] * H * W * 4:
                raise ValueError('Unrecognized source ' + name)
            source = np.memmap(src, mode='r', dtype='u1', shape=(9, H, W, 4))
            for index, image in enumerate(source):
                if not np.all(image[..., 3] == 255):
                    raise ValueError('A source was not opaque')
                plane = np.ascontiguousarray(image[..., :3])
                # Invertible inter-channel and horizontal differences, modulo 256.
                plane[:, :, 0] -= plane[:, :, 1]
                plane[:, :, 2] -= plane[:, :, 1]
                plane[:, 1:, :] = plane[:, 1:, :] - plane[:, :-1, :]
                f.write(np.ascontiguousarray(plane.transpose(2, 0, 1)))
                writer.writerow([name, index, hashlib.sha256(image).hexdigest(), zlib.crc32(image)])
    if digest(manifest) != INPUTS or digest(packet) != PACKET:
        raise ValueError('Packet differs from the measured run')
    packet.rename(out / 'first-nine.gz')


def decode(host, folder):
    """Compare the actual C++ decoder to the hashes of all 180 source frames."""
    if digest(ROOT / 'inputs.csv') != INPUTS or digest(folder / 'first-nine.gz') != PACKET:
        raise ValueError('Unexpected reference or packet')
    with (ROOT / 'inputs.csv').open(newline='') as f:
        refs = list(csv.DictReader(f))
    size = W * H * 4
    with subprocess.Popen([host.resolve(), '--inputs'], cwd=folder, stdout=subprocess.PIPE) as proc:
        try:
            for row in refs:
                image = proc.stdout.read(size)
                if (
                    len(image) != size
                    or hashlib.sha256(image).hexdigest() != row['rgba_sha256']
                    or zlib.crc32(image) != int(row['rgba_crc32'])
                ):
                    raise ValueError('Frame mismatch')
            if proc.stdout.read(1) or proc.wait():
                raise ValueError('Excess frames or incomplete decoder run')
        finally:
            if proc.poll() is None:
                proc.terminate()


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest='mode', required=True)
    encoder = sub.add_parser('pack')
    for arg in ('dataset', 'records', 'out'):
        encoder.add_argument(arg, type=Path)
    decoder = sub.add_parser('check')
    for arg in ('host', 'folder'):
        decoder.add_argument(arg, type=Path)
    args = parser.parse_args()
    if args.mode == 'pack':
        pack(args.dataset, args.records, args.out)
    else:
        decode(args.host, args.folder)
