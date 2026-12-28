"""Link one new changing-angle worker and preserve the prior camera executable unchanged."""
import argparse
from pathlib import Path
import shutil
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from device_score import require, signed
from probe import build
from sweep import prepare
from sweep_score import CAMERA, CONTINUATION, FOLLOW_MODULES, FOLD_MODULES
from worker import link


FOLLOW_TREE = '205e98c38fcf075f91676f45710f1cb3e59a01c568e2d89c5152badca3dc7555'
FOLD_TREE = 'b22294dbee20e50023e393dea8a156373346141291cc66b4527d9e93c007fc0a'


def make(study, adapter, prior, candidate, output, *, ndk=None, existing=None, fold=False):
    require(not output.is_relative_to(prior), 'separate output')
    require(build.tree_digest(candidate / 'trial') == (FOLD_TREE if fold else FOLLOW_TREE), 'candidate source')
    signed(candidate / 'modules.json', FOLD_MODULES if fold else FOLLOW_MODULES)
    control = prior / 'arc-1080'
    if ndk:
        signed(control, CONTINUATION if fold else CAMERA)
    kit = prepare(study, adapter, candidate, output, existing)
    for name in ('kit.cc', 'observe.h', 'compare.h', 'control_error.cpp', 'worker.h'):
        require((kit / name).read_bytes() == (prior / 'kit' / name).read_bytes(), name + ' changed')
    link(adapter, candidate, kit, output, ndk, recipes={'arc': ('arc', [])})
    shutil.copy2(control, output / 'current-1080')
    for name in ('clip-1080.gz', 'current-1080', 'arc-1080'):
        print(name, build.digest(output / name))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('study', 'adapter', 'prior', 'candidate', 'output', '--ndk', '--existing'):
        parser.add_argument(key, type=lambda p: Path(p).resolve())
    parser.add_argument('--fold', action='store_true', help='use the continuation worker as control')
    make(**vars(parser.parse_args()))
