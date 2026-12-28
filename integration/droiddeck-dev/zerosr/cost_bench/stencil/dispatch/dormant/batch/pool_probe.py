"""Coalesce unchanged static and per-frame descriptor updates in bounded local storage."""
import argparse
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import eco_probe as eco
from quiet_guard import exercise
from quiet_probe import build, change, compile_shaders, measured_program, require

CANDIDATE = 'b4819477d1b47379391643ac6c504e9fd6ef3402025f2ceebcf408719b0751f0'
MANIFEST = 'e600b599a238d1c1728d54440f9b3c815449a17603e3bbcd51d484ee6f2515c9'
NOTES = {'lean-1080': '4eded42ed2018f39435c9fc0ca8976ee096d8341',
         'lean-720': '243f5712cc3832773a5d42db0d35ccb9f7c5adba'}


def pins():
    original = eco.pins()
    for name, digest in (
        ('pool.sha256', MANIFEST),
        ('updates.patch', '542f245660291037463e6f917ab12404f02fab7a9421153b01e6c20757d1b997'),
        ('trace.h', 'ce71dbdbed2a38150975911b319ccfd414e669b62f910337b1aace469a6eb069'),
        ('quiet-traces.json', 'ebe827f25a72e0e10cb0533016aed0fce9d6b498a048cda2f6dc707fa1d2ff7e'),
    ):
        require(build.digest(HERE / name) == digest, name)
    hashes = dict(line.split()[::-1] for line in (HERE / 'pool.sha256').read_text().splitlines())
    require(hashes.keys() == original.keys(), 'manifest layout')
    for name, expected in original.items():
        if not name.startswith('base-'):
            require(hashes[name.replace('lean-', 'base-')] == expected, 'control or driver')
    return hashes


def option(export, tree):
    require(build.tree_digest(export) == eco.ECO and not tree.is_relative_to(export), 'measured control')
    pins()
    shutil.copytree(export, tree)
    subprocess.run(['git', 'apply', '--no-index', HERE / 'updates.patch'], cwd=tree, check=True)
    require(build.tree_digest(tree) == CANDIDATE, 'changed experiment')


def host(kit, tree):
    select = tree / 'src/df/dispatch/select.h'
    select.write_text(change(select.read_text(),
                             '  return MeasuredDispatchDriver(properties.properties, driver.driverID);',
                             '  return driver.driverID==VK_DRIVER_ID_MESA_LLVMPIPE;'))
    main = kit / 'kit.cc'
    main.write_text('#include <map>\n' + main.read_text())
    probe = kit / 'submit.h'
    insert = (HERE / 'trace.h').read_text()
    probe.write_text(change(probe.read_text(), '    ++updates;', insert + '    ++updates;'))


def replay(export, dd, out, ndk=None, *, base=False, guard=None):
    hashes = pins()
    require(not out.is_relative_to(dd), 'output outside build inputs')
    require(not ndk or not (base or guard), 'the device packet reuses the signed control')
    kit = eco.prepare(export, out)
    tree = out / 'export'
    if base:
        shutil.copytree(export, tree)
    else:
        option(export, tree)
    if not ndk:
        host(kit, tree)
    if guard:
        signature = '        MUST(out.call==uint32_t(6*(factor-1)+2) && cost.built==12);\n'
        exercise(kit, tree, False, guard == 'halo', signature)
    if not base:
        cases = kit / 'reload-cases.h'
        text = change(cases.read_text(), 'MUST(out.call==out.updates);', 'MUST(out.call==uint32_t(factor-1));')
        binds = 8 if guard == 'halo' else 6
        key = f'MUST(out.call==uint32_t({binds}*(factor-1)+2'
        cases.write_text(change(text, key, key.replace('out.call', 'out.updates')))
    compile_shaders(tree, dd, out, kit, ndk)
    for name in NOTES:
        program = out / 'replay' / name.replace('lean-', 'fg-')
        eco.linked(tree, program.read_bytes())
        if ndk:
            strip = ndk / 'toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip'
            with tempfile.TemporaryDirectory() as temp:
                path = Path(temp) / name
                subprocess.run([strip, '--strip-unneeded', program, '-o', path], check=True)
                print(name, build.digest(path), measured_program(name, path.read_bytes(), hashes[name], NOTES))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('export', 'dd', 'out'):
        parser.add_argument(name, type=lambda p: Path(p).resolve())
    parser.add_argument('--ndk', type=lambda p: Path(p).resolve())
    parser.add_argument('--base', action='store_true')
    parser.add_argument('--guard', choices=('crop', 'halo'))
    replay(**vars(parser.parse_args()))
