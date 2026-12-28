"""Replay the same tested GPU planner and scheduler with and without the camera extension."""
import argparse
import hashlib
from pathlib import Path
import re
import shutil
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from device_score import require, signed
from pair import FOLD_TREE, FOLD_MODULES, build
from planner import source
from worker import link

ANDROID = 'd7c7d63f25dc9eb4700b0adb56009a9cf094e48e3a1280585d83553bbaa99fcb'
HOST = 'ffce79e21c24a668d3a64f064a6977f59f5fad036c2603a616c4449e298c413e'
KIT = '4a6912f15eb501cd406ebdf0da7c6f14a11e3a44d98597cedfe7d90aab7a5d5c'
TEMPLATE = 'b59f2f8f248c8681c1b4d1e2d7166086d8826f350d20344050370185dcd358b8'
CLIP = 'ae8002cdeb4c6d9fc74f982e2052a25eed4b365b0d45d62001880659fbc6af43'


def check_kit(kit):
    text = ''.join(f'{build.digest(p)}  {p.name}\n' for p in sorted(kit.iterdir()) if p.name != 'CMakeLists.txt')
    require(hashlib.sha256(text.encode()).hexdigest() == KIT, 'different compositor clock or adapter')
    template = (kit / 'CMakeLists.txt').read_text()
    normal = re.sub(r'set\(root "[^"]+"\)', 'set(root "GPU")', template)
    require(hashlib.sha256(normal.encode()).hexdigest() == TEMPLATE, 'changed CMake wrapper')
    return normal.replace('set(root "GPU")', 'set(root "' + str(build.GPU) + '")')


def make(adapter, prior, candidate, output, ndk=None):
    require(not any(output.is_relative_to(d) for d in (adapter, prior, candidate, HERE)), 'separate directory')
    require(build.tree_digest(candidate / 'trial') == FOLD_TREE, 'changed camera extension')
    signed(candidate / 'modules.json', FOLD_MODULES)
    signed(prior / 'join-1080', ANDROID if ndk else HOST)
    signed(prior / 'clip-1080.gz', CLIP)
    _, revised, _ = source(adapter, candidate)
    require((prior / 'kit/adapter.cpp').read_text() == revised, 'planner changed')
    template = check_kit(prior / 'kit')
    output.mkdir()
    kit = output / 'kit'
    shutil.copytree(prior / 'kit', kit)
    (kit / 'CMakeLists.txt').write_text(template)
    flags = [f'-DADAPTER={kit / "adapter.cpp"}', '-DEVEN_TEST=1']
    link(adapter, candidate, kit, output, ndk, recipes={'arc': ('arc', flags)})
    shutil.copy2(prior / 'join-1080', output / 'current-1080')
    shutil.copy2(prior / 'clip-1080.gz', output / 'clip-1080.gz')
    require(check_kit(kit) == template, 'mutated kit')
    for name in ('clip-1080.gz', 'current-1080', 'arc-1080'):
        print(name, build.digest(output / name))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('adapter', 'prior', 'candidate', 'output', '--ndk'):
        parser.add_argument(key, type=lambda p: Path(p).resolve())
    make(**vars(parser.parse_args()))
