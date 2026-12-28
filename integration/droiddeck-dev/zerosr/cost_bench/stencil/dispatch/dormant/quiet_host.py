"""Run a local llvmpipe replay and compare enabled crop, disabled crop and halo controls."""
import argparse
import csv
import json
import os
from pathlib import Path
import shutil
import subprocess

from quiet_probe import require
from quiet_report import analyze, files


def launch(program, folder, output, mode, **flags):
    env = {k: v for k, v in os.environ.items() if k not in ('BAD_CROP', 'PACKED_CROP', 'CACHE_TEST_TURNIP')}
    env.update(flags)
    require(env.get('VK_DRIVER_FILES', '').split('/')[-1].startswith('lvp_icd'), 'select llvmpipe explicitly')
    with output.with_suffix('.csv').open('wb') as stream, output.with_suffix('.err').open('wb') as err:
        subprocess.run([program, str(mode)], cwd=folder, stdout=stream, stderr=err, env=env, check=True)


def run(root):
    for arm in ('whole', 'lean'):
        out = root / f'quiet-{arm}-results'
        out.mkdir()
        for h in (720, 1080):
            drivers = ('system', 'turnip') if h == 720 else ('turnip', 'system')
            directory = out / str(h)
            directory.mkdir()
            for i in ([1, 2, 0, 9] if arm == 'lean' else [1, 2, 0]):
                if i == 9:
                    directory = out / f'old-{h}'
                    shutil.copytree(root / f'quiet-whole-results/{h}/cache', directory / 'cache')
                for driver in drivers:
                    flags = {'CACHE_TEST_TURNIP': '1'} if driver == 'turnip' else {}
                    launch(root / f'quiet-{arm}-host/replay/fg-{h}', directory,
                           out / f'{driver}-{h}-{i}', 2 if i == 9 else i, **flags)
    for arm in ('base', 'lean'):
        for gate in ('crop', 'halo'):
            out = root / f'quiet-guard-{arm}-{gate}'
            for h in (720, 1080):
                for mode, flags in [('rgba', {}), ('reject', {'BAD_CROP': '1'}), ('packed', {'PACKED_CROP': '1'})]:
                    path = out / f'{h}-{mode}'
                    path.mkdir()
                    launch(out / f'replay/fg-{h}', path, path, 1, **flags)


def guard(root, h, mode, halo, original):
    anchors = None
    gate = 'halo' if halo else 'crop'
    for arm in ('base', 'lean'):
        path = root / f'quiet-guard-{arm}-{gate}/{h}-{mode}'
        lines = path.with_suffix('.err').read_text().splitlines()
        require(len(lines) == 2 and lines[0].startswith('driver=13 '), 'validation diagnostics')
        files(lines[1], {}, 'system', 1)
        csv_path = path.with_suffix('.csv')
        if mode == 'reject':
            text = csv_path.read_text().splitlines()
            require(len(text) == 2 and text[-1] == 'unsupported', 'expected rejected RGBA crop')
            continue
        with csv_path.open() as handle:
            rows = list(csv.DictReader(handle))
        expected = 12 + int(halo) + int(mode == 'packed')
        require(len(rows) == 5, 'guard sequence')
        for j, row in enumerate(rows):
            require(int(row['setup_n']) == (14 if arm == 'base' else expected), 'guard setup count')
            require(int(row['height']) == h and int(row['frame']) == j and int(row['driver']) == 13 and
                    int(row['factor']) == (2, 4, 2, 3, 4)[j] and int(row['compile_n']) == (2, 1, 0, 0, 0)[j],
                    'guard order')
        pixels = [int(row['crc']) for row in rows]
        if arm == 'base':
            anchors = pixels
        require(pixels == anchors, 'different guard pixels')
    if mode == 'reject':
        return dict(height=h, halo=halo, mode=mode, rejected=True)
    if mode == 'rgba' and not halo:
        require(original == anchors, 'changed ordinary output')
    return dict(height=h, halo=halo, mode=mode, pipelines=expected, fingerprints=anchors)


def audit(root):
    rows = analyze(root, host=True)
    seeds = {r['height']: r['fingerprints'] for r in rows}
    require(all(r['fingerprints'] == seeds[r['height']] for r in rows), 'changed driver simulation')
    controls = [guard(root, h, mode, halo, seeds[h]) for h in (720, 1080)
                for mode in ('rgba', 'packed', 'reject') for halo in (False, True)]
    for normal, enabled in zip(controls[::2], controls[1::2], strict=True):
        if normal['mode'] != 'reject':
            require(normal['fingerprints'] != enabled['fingerprints'], 'inactive halo control')
    return dict(restarts=rows, guards=controls)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=lambda p: Path(p).resolve())
    parser.add_argument('--run', action='store_true')
    args = parser.parse_args()
    if args.run:
        run(args.root)
    print(json.dumps(audit(args.root), indent=2))
