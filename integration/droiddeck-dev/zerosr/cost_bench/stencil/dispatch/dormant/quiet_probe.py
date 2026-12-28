"""Rebuild the exact startup comparison for two unreachable pipelines."""
import argparse
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import fg_probe
from cache_probe import WHOLE, build, change, compile_shaders, control, require
from check_startup import measured_program
from dispatch_option import shader, stages
from fg_report import CENTER

LEAN = '20d9978552ffa9748d4881d24fad6bc734bbe857c0893565e4f2a8254f26629d'
PATCH = '63101193f6fdba7e37d2013ee90498771a98c087fb770b09594304b1938add46'
MANIFEST = '0af353f4f92c17d6b2db8238539b703845266fe733e0f47176ae1e13f70f29f2'
NOTES = {'lean-720': 'b80b859f4264620adc3b3f8abd96c7e6605ba42f',
         'lean-1080': '219e0ff9eaec92829f1fb0486307ac1cc5ee6a4c'}


def pins():
    previous = HERE.parent / 'center.sha256'
    path = HERE / 'quiet.sha256'
    require(build.digest(previous) == CENTER and build.digest(path) == MANIFEST, 'packet')
    require(build.digest(HERE / 'quiet.patch') == PATCH, 'patch')
    hashes = dict(line.split()[::-1] for line in path.read_text().splitlines())
    for row in previous.read_text().splitlines():
        sha, name = row.split()
        require(hashes[name.replace('fg-', 'base-')] == sha, 'changed control')
    return hashes


def option(whole, tree):
    pins()
    require(build.tree_digest(whole) == WHOLE and not tree.is_relative_to(whole), 'measured Auto')
    shutil.copytree(whole, tree)
    subprocess.run(['git', 'apply', '--no-index', HERE / 'quiet.patch'], cwd=tree, check=True)
    require(build.tree_digest(tree) == LEAN, 'changed candidate')


def android(out, ndk):
    hashes = pins()
    strip = ndk / 'toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip'
    with tempfile.TemporaryDirectory() as tmp:
        for name in NOTES:
            path = Path(tmp) / name
            binary = out / 'replay' / name.replace('lean-', 'fg-')
            subprocess.run([strip, '--strip-unneeded', binary, '-o', path], check=True)
            print(build.digest(path), name, measured_program(name, path.read_bytes(), hashes[name], NOTES))


def replay(whole, dd, out, ndk=None, *, base=False, guard=None):
    pins()
    require(not out.is_relative_to(dd) and build.tree_digest(whole) == WHOLE, 'fresh output outside inputs')
    require(not ndk or not guard, 'forced controls are host only')
    original = control(whole, out)
    kit = fg_probe.source_tree(original, out)
    if base and ndk:
        compile_shaders(whole, dd, out, kit, ndk)
        fg_probe.check(out, ndk, whole=True)
        return
    tree = out / 'export'
    if base:
        shutil.copytree(whole, tree)
    else:
        option(whole, tree)
    if not ndk:
        # Keep the driver's real selector in every Android binary. Exercise the
        # measured path under software Vulkan only in a private host copy.
        select = tree / 'src/df/dispatch/select.h'
        select.write_text(change(select.read_text(),
                                 '  return MeasuredDispatchDriver(properties.properties, driver.driverID);',
                                 '  return driver.driverID==VK_DRIVER_ID_MESA_LLVMPIPE;'))
    cases = kit / 'reload-cases.h'
    text = cases.read_text()
    start = text.index('        MUST(out.call==uint32_t(driver==VK_DRIVER_ID_MESA_LLVMPIPE?')
    stop = text.index('        MUST(cache_calls==', start)
    updates, count = (8, 14) if base else (6, 12)
    test = f'        MUST(out.call==uint32_t({updates}*(factor-1)+2) && cost.built=={count});\n'
    cases.write_text(text[:start] + test + text[stop:])
    if guard:
        from quiet_guard import exercise
        exercise(kit, tree, base, guard == 'halo', test)
    compile_shaders(tree, dd, out, kit, ndk)
    for h in (720, 1080):
        binary = (out / f'replay/fg-{h}').read_bytes()
        for name, _, _ in stages():
            plain = build.binary(shader(tree, name).read_bytes())
            trial = build.binary((tree / 'src/df/dispatch' / f'{name}.h').read_bytes())
            require(trial != plain and binary.count(trial) == binary.count(plain) == 1, 'fallback module')
    if ndk:
        android(out, ndk)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('whole', 'dd', 'out'):
        parser.add_argument(name, type=lambda p: Path(p).resolve())
    parser.add_argument('--ndk', type=lambda p: Path(p).resolve())
    parser.add_argument('--base', action='store_true')
    parser.add_argument('--guard', choices=('crop', 'halo'))
    args = parser.parse_args()
    replay(args.whole, args.dd, args.out, args.ndk, base=args.base, guard=args.guard)
