"""Build static software and Android probes for the real private GPU cache callback."""
import argparse
from pathlib import Path
import shutil
import subprocess
import tempfile

from cache_probe import HERE, change, compile_shaders, control, generate, require


def check(out, ndk, policy=False):
    from cache_report import digest
    from check_startup import measured_program
    from reload_report import MANIFEST
    notes = {'fg-720': 'b2394b8a5434a186e81d8fd6e720c36fe0d8a679',
             'fg-1080': 'd5807c46361b7301c226b5b253d0b0e5c5b30931'}
    expected = MANIFEST
    manifest = HERE / 'reload.sha256'
    if policy:
        from policy_report import MANIFEST as POLICY
        expected = POLICY
        notes = {'fg-720': '0a8086ff804b9eb781b3e68bda666e2cb4c0b614',
                 'fg-1080': '8e9172b84950210ea19ce66b3504ad852e40f24f'}
        manifest = HERE / 'policy.sha256'
    require(digest(manifest) == expected, 'packet identity')
    hashes = dict(line.split()[::-1] for line in manifest.read_text().splitlines())
    strip = ndk / 'toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip'
    with tempfile.TemporaryDirectory() as tmp:
        for name in notes:
            path = Path(tmp) / name
            subprocess.run([strip, '--strip-unneeded', out / 'replay' / name, '-o', path], check=True)
            identity = measured_program(name, path.read_bytes(), hashes[name], notes)
            print(digest(path), name, identity)


def previous_provider():
    # Exact private callback measured by both historical packets.
    # The current policy may change without silently changing their binaries.
    from cache_report import digest
    path = HERE / 'system-provider.h'
    require(digest(path) == '953eef5ff0761321cfeee077db8f743f96e55c00c4aa7e24fc8c60e82031e296',
            'system-only provider')
    return path.read_text()


def prepare(export, out, policy=False):
    kit = generate(export, out)
    (kit / 'provider.h').write_text(previous_provider())
    text = (kit / 'kit.cc').read_text()
    text = change(text, '#include "cache-cases.h"', '#include "reload-cases.h"')
    (kit / 'kit.cc').write_text(text)
    cases = (kit / 'cache-cases.h').read_text().split('long file_bytes()', 1)[0]
    (kit / 'cache-cases.h').write_text(cases)
    cases_file = 'policy-cases.h' if policy else 'reload-cases.h'
    shutil.copyfile(HERE / cases_file, kit / 'reload-cases.h')
    shutil.copyfile(HERE / 'reload-glue.h', kit / 'reload-glue.h')
    return kit


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ('export', 'dd', 'out'):
        parser.add_argument(arg, type=lambda p: Path(p).resolve())
    parser.add_argument('--ndk', type=lambda p: Path(p).resolve())
    parser.add_argument('--check', action='store_true', help='check the measured Android program')
    parser.add_argument('--policy', action='store_true', help='test one all-effects or off engine per process')
    args = parser.parse_args()
    if args.check and not args.ndk:
        parser.error('--check requires --ndk')
    original = control(args.export, args.out)
    source = prepare(original, args.out, args.policy)
    compile_shaders(original, args.dd, args.out, source, args.ndk)
    if args.check:
        check(args.out, args.ndk, args.policy)
