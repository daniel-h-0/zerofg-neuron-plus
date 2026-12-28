"""Stage an independently pinned continuation experiment. Never modify the supplied release engine."""
import argparse
import hashlib
from pathlib import Path
import shutil
import subprocess


HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[4]
TURN = HERE.parent.relative_to(ROOT)
PATCH = '188147ef73906d60b95a8188105a9743e36ca9d8b5edfeda9e7d0d4f8669003a'
OLD = '7ab2bbcd42d4438fb62dda9f5cfedc42d0540cf0f656c21009d4fc98123482d2'
NEW = '2aa12b0631a91fd23eee57681c836ea4e9bd855402917e1d17edaba14969e659'
BORDER = 'e9e6a221cc9ce6be6b96b3f43a83d045e3cd798f41bf347f598207a79cbda3de'
SECOND = 'bc5c3ee85912746b3d90a66599e6cce1adb25c97489c7359dc355466de01ee7c'
PROTECTED = '848113e7a6022cceed223b505f529a90ddc91e6896c4808b62981f12e7a10ed3'
BUILDER = 'bda3eb509792f4f2604dcdea5efaf830640a9a82a142c59a6a960d55878754dc'
FILES = ('arc_methods.inc', 'df_arc.comp', 'df_arc_gate.comp', 'modules.json', 'probe.py')


def digest(folder):
    table = hashlib.sha256()
    for name in FILES:
        table.update(hashlib.sha256((folder / name).read_bytes()).digest())
    return table.hexdigest()


def stage(out, *, fold=False):
    if out.exists() or out.is_relative_to(ROOT):
        raise ValueError('choose a new external directory')
    patch = HERE / 'follow.patch'
    if hashlib.sha256(patch.read_bytes()).hexdigest() != PATCH or digest(HERE.parent) != OLD:
        raise ValueError('unrecognized camera sources')
    out.mkdir()
    for tree in ('cost_bench', 'app/gpu'):
        shutil.copytree(ROOT / tree, out / tree, ignore=shutil.ignore_patterns('__pycache__', '*.pyc'))
    trial = out / TURN
    subprocess.run(['git', 'apply', '--no-index', patch], cwd=trial, check=True)
    if digest(trial) != NEW:
        raise ValueError('unrecognized candidate')
    if fold:
        extra = HERE / 'fold.patch'
        protected = HERE / 'protected.glsl'
        if hashlib.sha256(extra.read_bytes()).hexdigest() != SECOND or hashlib.sha256(protected.read_bytes()).hexdigest() != PROTECTED:
            raise ValueError('changed border experiment')
        # The measured source tree contains one extra empty line in this include.
        (trial / protected.name).write_bytes(protected.read_bytes() + b'\n')
        subprocess.run(['git', 'apply', '--no-index', extra], cwd=trial, check=True)
        if digest(trial) != BORDER or hashlib.sha256((trial / 'device_build.py').read_bytes()).hexdigest() != BUILDER:
            raise ValueError('unexpected guarded worker')
    return trial


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path)
    parser.add_argument('--fold', action='store_true', help='add the guarded border shader')
    args = parser.parse_args()
    print(stage(args.output.resolve(), fold=args.fold))
