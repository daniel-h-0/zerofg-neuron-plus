"""Compare private fast-drop and paced-groups builds at each verified base."""
import argparse
import json
from pathlib import Path
import re
import subprocess
import sys

from plan_abi import BASES, GPU, TRIAL, checked_archive, digest, symbols


def payload(path, readelf):
    data = path.read_bytes()
    notes = subprocess.check_output([readelf, '-n', path], text=True)
    ids = re.findall(r'Build ID: ([a-f0-9]{40})\b', notes)
    if len(ids) != 1:
        raise ValueError('expected one 20-byte build ID')
    token = bytes.fromhex(ids[0])
    if data.count(token) != 1:
        raise ValueError('ambiguous build ID')
    return data.replace(token, bytes(len(token)))


def compare(llvm, base, stages):
    sys.path.insert(0, str(GPU.parent))
    from prepare import verify_pair, verify_probe
    old, new = stages
    table = json.loads(Path(__file__).with_name('plan-abi.json').read_text())
    expected, = [r for r in table if r['revision'] == base]
    for stage, paced in [(old, False), (new, True)]:
        native = stage / 'native'
        receipt = json.loads((native / 'build.json').read_text(encoding='utf-8-sig'))
        if (receipt['droiddeck'] != base or receipt['reference'] != expected['reference'] or
                ('gpuPacedGroups' in receipt) != paced):
            raise ValueError('wrong compositor configuration')
        checked_archive(native / 'dd.tar', base)
        TRIAL['verify'](native, receipt)
        verify_pair(native, receipt)
        verify_probe(stage, receipt)
        names = symbols(llvm / 'llvm-nm', native / 'libdroiddeckwayland.so')
        if digest(json.dumps(names).encode()) != expected['sha256']:
            raise ValueError('unexpected dynamic export')
    before, after = [payload(s / 'gpu/libzerogpucheck.so', llvm / 'llvm-readelf') for s in stages]
    if before != after:
        raise ValueError('compositor clock should leave GPU probe code unchanged')
    return dict(revision=base, adapter=receipt['gpuFastDrop'], clock=receipt['gpuPacedGroups'],
                entries=len(names), exports=expected['sha256'], probe=digest(after))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('llvm', type=Path)
    for rev in BASES:
        parser.add_argument('--' + rev[:7], required=True, type=Path, nargs=2, metavar=('DROP', 'PACED'))
    args = parser.parse_args()
    print(json.dumps([compare(args.llvm, rev, vars(args)[rev[:7]]) for rev in BASES], indent=2))
