"""Run or verify actual mixed-route software Vulkan draws under each dispatch selector."""
import argparse
import csv
import hashlib
import json
import os
from pathlib import Path
import subprocess

from cache_report import require
from first_report import scene

OPTIONS = ('base', 'GPU_CROP=1', 'GPU_PACKED=1', 'GPU_TRANSFER=1', 'GPU_IDENTITY=0', 'GPU_IDENTITY=2',
           'GPU_IDENTITY=3', 'GPU_IDENTITY=4', 'GPU_COMPAT=1', 'GPU_MODERN=1', 'GPU_QCOM=1')


def execute(build_dir, output):
    icd = os.getenv('VK_DRIVER_FILES', '')
    require(Path(icd).name.startswith('lvp_icd.') and ':' not in icd
            and icd == os.getenv('VK_ICD_FILENAMES'), 'select llvmpipe')
    clean = dict(os.environ, VK_INSTANCE_LAYERS='VK_LAYER_KHRONOS_validation',
                 VK_LAYER_ENABLES='VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT')
    for flag in OPTIONS:
        if flag != 'base':
            clean.pop(flag.split('=')[0], None)
    output.mkdir(parents=True)
    for h in (720, 1080):
        for variant in OPTIONS:
            env = clean.copy()
            if variant != 'base':
                k, v = variant.split('=')
                env[k] = v
            target = output / f'{variant}-{h}.csv'
            with target.open('xb') as log, target.with_suffix('.err').open('xb') as errors:
                subprocess.run([build_dir / f'replay/fg-{h}'], cwd=output, env=env, check=True,
                               stdout=log, stderr=errors)


def validate(output):
    result = []
    for height in (720, 1080):
        keys = {}
        for option in OPTIONS:
            path = output / f'{option}-{height}.csv'
            diagnostics = path.with_suffix('.err').read_text().splitlines()
            require(len(diagnostics) == 1 and diagnostics[0].startswith('driver=13 '), 'Vulkan diagnostics')
            with path.open() as f:
                rows = list(csv.DictReader(f))
            injected = option in ('base', 'GPU_IDENTITY=2', 'GPU_PACKED=1', 'GPU_TRANSFER=1', 'GPU_CROP=1')
            report = scene(rows, 'host', height, joined=injected, packed=option == 'GPU_PACKED=1',
                           pure_transfer=option == 'GPU_TRANSFER=1', crop=option == 'GPU_CROP=1')
            picture = [r[f'step{j}_crc'] for r in rows for j in range(4) if r['arm'] == '0']
            if option == 'base' or option.startswith('GPU_IDENTITY='):
                require(keys.setdefault('auto', picture) == picture, 'different Auto results')
            identity = [{k: v for k, v in r.items() if not k.endswith(('_ns', '_ms'))} for r in rows]
            digest = hashlib.sha256(json.dumps(identity, sort_keys=True).encode()).hexdigest()
            result.append(dict(height=height, option=option, joined=injected, setup=report['setup'],
                               pairs=len(rows) * 2, phases=len(rows) * 4, sha256=digest))
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=lambda p: Path(p).resolve())
    parser.add_argument('--run', type=lambda p: Path(p).resolve())
    args = parser.parse_args()
    if args.run:
        execute(args.run, args.output)
    print(json.dumps(validate(args.output), indent=2))
