"""Check the *actual* DroidDeck base and compare every defined dynamic name and type."""
import argparse
import hashlib
import json
from pathlib import Path
import runpy
import subprocess
import tarfile

GPU = Path(__file__).resolve().parents[4] / 'app/gpu'
TRIAL = runpy.run_path(str(GPU / 'fast_drop.py'))
NAMES = ('ordinary', 'joined', 'whole', 'eco', 'camera', 'dispatch')
BASES = {
    '5e3228af77cc7fc44613ee531684f6df3db63348':
        '30ceb325de414252d800bd976243a107717086fb20e44736a8c003d99c8feb5e',
    'cc7a51d9788b640994cb42225d4af02f3749cba1':
        'd77eaa8baaa0b227817c803812e19e368a76bf8d60d248eac6aa4421b76a747e',
}


def digest(data):
    return hashlib.sha256(data).hexdigest()


def checked_archive(tar, revision, pins=BASES):
    with tarfile.open(tar) as source:
        if source.pax_headers.get('comment') != revision:
            raise ValueError('source archive and build revision disagree')
    result = digest(tar.read_bytes())
    if pins.get(revision) != result:
        raise ValueError('source archive differs from retained control')
    return result


def symbols(nm, lib):
    listing = subprocess.check_output([nm, '-D', '--defined-only', lib], text=True)
    return sorted(tuple(row.split()[-2:]) for row in listing.splitlines() if row.strip())


def report(nm, native, folder, expected):
    meta = json.loads((native / 'build.json').read_text(encoding='utf-8-sig'))
    if meta['droiddeck'] != expected:
        raise ValueError('requested base and actual build differ')
    archive = checked_archive(native / 'dd.tar', expected)
    TRIAL['verify'](native, meta)
    lib = native / 'libdroiddeckwayland.so'
    if meta['compositor'] != digest(lib.read_bytes()):
        raise ValueError('unrecognized staged compositor')
    entries = symbols(nm, lib)
    if not entries:
        raise ValueError('empty symbol table')
    for name in NAMES:
        if symbols(nm, folder / (name + '.so')) != entries:
            raise ValueError('changed export in ' + name)
    return dict(base=expected[:7], revision=expected, archive=archive, reference=meta['reference'],
                entries=len(entries), sha256=digest(json.dumps(entries).encode()),
                planner=meta['gpuFastDrop'], linked=[*NAMES, 'fastDrop'])


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('nm', type=Path)
    for rev in BASES:
        parser.add_argument('--' + rev[:7], required=True, type=Path, nargs=2, metavar=('NATIVE', 'LINKS'))
    args = parser.parse_args()
    rows = [report(args.nm, *vars(args)[revision[:7]], revision) for revision in BASES]
    print(json.dumps(rows, indent=2))
