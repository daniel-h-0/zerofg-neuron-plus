"""Rebuild the opt-in post-reconstruction silhouette experiment in a fresh lab tree."""
import argparse
import hashlib
import struct
from pathlib import Path
import shutil
import subprocess
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import build  # noqa: E402

TREES = {
    'ink': '0c3d2d51df0cbdaf76d587e3e43dab07d9b851871a5abe48fc822462e84c6a71',
    'conservative': '087e12c70a4f33bfdb76eb785702caafc2dee43d596a95c158c30123e4774b43'
}
PACKET = '16ee6c8b7c00245395e8ec69a7d76675593c56f4b129f89be5cc9a2c9c1fa941'
FINGERPRINTS = {
    720: 'd5b1596528453c4905db7fe362f12ada08f6a51b71d4960eae909b938e2b7fbe',
    1080: '7db7b14f940e67d1f23127f4ceefff676aacf7fc685cdfc07b8c71c8e416f7f5'
}


def require(ok, message):
    if not ok:
        raise ValueError(message)


def inputs():
    manifest = HERE / 'payload.sha256'
    require(build.digest(manifest) == PACKET, 'test packet')
    for height, expected in FINGERPRINTS.items():
        require(build.digest(HERE / f'clip-{height}.json') == expected, 'changed clip provenance')
    return dict(row.split()[::-1] for row in manifest.read_text().splitlines())


def option(fast, layer, target, arm):
    inputs()
    build.check_sources(fast, layer)
    require(all(not target.is_relative_to(root) for root in (fast, layer, HERE.parent)),
            'prepare a new folder outside the exports and study')
    shutil.copytree(layer, target)
    subprocess.run(['git', 'apply', '--no-index', HERE / 'history.patch'], cwd=target, check=True)
    for name in ('df_flat', 'df_paint'):
        source = 'df_conservative' if arm == 'conservative' and name == 'df_paint' else name
        # The original shader export includes one empty line at EOF.
        target_file = target / f'shaders/df/{name}.comp'
        target_file.write_bytes((HERE / f'{source}.comp').read_bytes() + b'\n')
    for name, stem, flags in build.recipes(True):
        if name not in build.EXTRA:
            continue
        header = target / f'shaders/prebuilt/rc3/{name}.h'
        subprocess.run([sys.executable, '-B', 'tools/compile_vulkan13_shader.py',
                        f'shaders/df/{stem}.comp', header, f'zerofg_{name}_spv',
                        *['-D'+flag for flag in flags]], cwd=target, check=True)
        subprocess.run(['spirv-val', '--target-env', 'vulkan1.3', '-'],
                       input=build.binary(header.read_bytes()), check=True)
    require(build.tree_digest(target) == TREES[arm], 'unexpected overlay export')
    print('verified', arm, TREES[arm], target)


def compare_build(exe, height):
    """Ignore only the linker note that includes the private NDK debug paths."""
    expected = inputs()[f'fg-{height}']
    if build.digest(exe) == expected:
        return 'exact ELF'
    notes = {720: '97829201bb88a40a8c3581f5c20ab6d53316c127', 1080: '6454e1e024b48a1f7e52d79df58d5010c180452d'}
    data = exe.read_bytes()
    head = struct.pack('<III4s', 4, 20, 3, b'GNU\0')
    require(data[0x320:0x330] == head and data.count(head) == 1, 'GNU note')
    compared = data[:0x330] + bytes.fromhex(notes[height]) + data[0x344:]
    require(hashlib.sha256(compared).hexdigest() == expected, 'changed stripped program')
    return 'identical except for GNU build ID'


def replay(fast, layer, dd, out, arm, ndk):
    tree = out / 'tree'
    option(fast, layer, tree, arm)
    kit = out / 'kit'
    kit.mkdir()
    shutil.copyfile(HERE.parent / 'kit.cc', kit / 'kit.cc')
    shutil.copyfile(HERE / 'ink-clips.h', kit / 'scenes.h')
    shutil.copyfile(HERE / 'ink-compare.h', kit / 'compare.h')
    launch = (HERE.parent / 'main.h').read_text()
    i = launch.index('    if(argc==2')
    j = launch.index('#endif', i)
    (kit / 'main.h').write_text(launch[:i] + '''    transfer=std::getenv("GPU_TRANSFER");
    packed=std::getenv("GPU_PACKED");
    compat=std::getenv("GPU_COMPAT");
''' + launch[j:])
    build.compile_pair(fast, tree, dd, out, kit, ndk)
    for height in (720, 1080):
        exe = out / f'replay/fg-{height}'
        if ndk:
            strip = ndk / 'toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip'
            subprocess.run([strip, '--strip-unneeded', exe], check=True)
        build.check_linked(fast, layer, tree, exe)
        print(build.digest(exe), exe)
        if ndk and arm == 'ink':
            print(compare_build(exe, height))
    require(build.tree_digest(tree) == TREES[arm], 'overlay after build')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ('fast', 'layer', 'output'):
        parser.add_argument(arg, type=lambda p: Path(p).resolve())
    parser.add_argument('--arm', choices=TREES, default='ink')
    parser.add_argument('--replay', type=lambda p: Path(p).resolve(), metavar='DROIDDECK')
    parser.add_argument('--ndk', type=lambda p: Path(p).resolve())
    args = parser.parse_args()
    if args.output.exists() or args.output.is_symlink():
        parser.error('use a fresh output path')
    if args.replay:
        replay(args.fast, args.layer, args.replay, args.output, args.arm, args.ndk)
    elif args.ndk:
        parser.error('--ndk requires --replay')
    else:
        option(args.fast, args.layer, args.output, args.arm)
