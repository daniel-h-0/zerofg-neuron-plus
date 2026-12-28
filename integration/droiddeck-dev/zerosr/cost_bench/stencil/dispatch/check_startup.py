"""Verify the arm64 software under test against the owner-run packet without changing its bytes."""
import argparse
import hashlib
from pathlib import Path
import struct
import subprocess
import tempfile

from cache_report import MANIFEST, digest, require
from rebuild import HERE


NOTES = {
    'fg-720': '91288cafff4d7e46e901cfe3e7c8d8629e4d817c',
    'fg-1080': '3fedc6a540fc475f1b3f0f59119d38c4250b6053',
    'step-720': '36f2501c985b32ddf1d867c65761f6ab446ea7f1',
    'step-1080': '415e4a56336401757618a260d7ee41e6ce61397e',
}


def measured_program(name, data, expected, notes=NOTES):
    if hashlib.sha256(data).hexdigest() == expected:
        return 'exact'
    # NDK debug paths enter only the build ID of these stripped files.
    # Compare in memory and report the actual hash in either case.
    head = struct.pack('<III4s', 4, 20, 3, b'GNU\0')
    require(data[0x320:0x330] == head and data.count(head) == 1, 'GNU note')
    normalized = data[:0x330] + bytes.fromhex(notes[name]) + data[0x344:]
    require(hashlib.sha256(normalized).hexdigest() == expected, 'changed stripped program')
    return 'only GNU build ID differs'


def check(cache, first, ndk):
    manifest = HERE / 'cache.sha256'
    require(digest(manifest) == MANIFEST, 'packet identity')
    hashes = dict(line.split()[::-1] for line in manifest.read_text().splitlines())
    strip = ndk / 'toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip'
    with tempfile.TemporaryDirectory() as d:
        for name in NOTES:
            kind, size = name.split('-')
            inputs = cache if kind == 'fg' else first
            if kind == 'fg':
                path = Path(d) / name
                subprocess.run([strip, '--strip-unneeded', inputs / 'replay' / name, '-o', path], check=True)
            else:
                path = inputs / 'replay' / ('fg-' + size)
            result = measured_program(name, path.read_bytes(), hashes[name])
            print(digest(path), name, result)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for param in ('cache', 'first', 'ndk'):
        parser.add_argument(param, type=Path)
    args = parser.parse_args()
    check(args.cache, args.first, args.ndk)
