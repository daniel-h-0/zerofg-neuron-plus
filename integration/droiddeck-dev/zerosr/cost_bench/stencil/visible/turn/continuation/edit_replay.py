"""Reproduce the private edit study under software Vulkan. No device connection."""
import argparse
import os
from pathlib import Path
import subprocess
import sys

from telemetry import HERE, require


def replay(work, out, dd, dispatch, study, captures, cache, station, splices, history, layers, chain):
    require(Path(os.environ.get('VK_DRIVER_FILES', '')).name in ('lvp_icd.json', 'lvp_icd.x86_64.json')
            and ':' not in os.environ['VK_DRIVER_FILES'], 'software ICD only')
    require(all(not out.is_relative_to(p) for p in
                (HERE, work, dd, dispatch, study, captures, cache, station, splices, history, layers, chain)),
            'separate output')
    out.mkdir()

    def run(cmd, dest, *args, raw=False):
        extension = '.txt' if dest.startswith('build-') else '.jsonl' if raw else '.json'
        name = out / (dest + extension)
        with name.open('xb') as results, (out / (dest + '.log')).open('xb') as log:
            subprocess.run([sys.executable, '-B', HERE / (cmd + '.py'), *args], check=True,
                           stdout=results, stderr=log)
        return name

    base = out / 'control'
    proposed = out / 'shader'
    native = study / 'turns/station'
    normal = station / 'packets.json'
    cut = splices / 'packets.json'
    camera = work / 'fold'
    run('telemetry', 'build-control', 'prepare', work / 'fold-host', dd, base)
    run('edit_shader', 'build-candidate', dispatch, dd, proposed)
    run('station_score', 'reference', native, cache, normal, work / 'ref', work / 'selector',
        station / 'scores.csv', '--per-pair', out / 'station-reference.jsonl')
    run('telemetry', 'trace-station', 'station', base, native, cache, normal)
    run('telemetry', 'actual-cut', 'station', proposed, native, cache, normal, '--select')
    run('splice_score', 'splice-gpu', 'score', base, native, cache, cut, raw=True)
    run('splice_score', 'actual-splice', 'score', proposed, native, cache, cut, raw=True)
    for mode in ('development', 'evaluation'):
        for prefix, folder in [('edit-', base), ('actual-', proposed)]:
            run('edit_evidence', prefix + mode, folder, captures, mode, raw=True)
    for h in ('720', '1080'):
        run('edit_evidence', 'edit-held-' + h, base, study, 'challenge', '--height', h, raw=True)
        run('coast_score', 'coast-gpu-' + h, study, study / 'turns', base, camera, h, raw=True)
    for prefix, folder in [('trace-', base), ('actual-', proposed)]:
        run('../verify', prefix + 'recordings', folder, '--recordings', captures)
        run('../verify', prefix + 'chain', folder, '--chain', history, layers, study / 'joint', chain)

    run('edit_review', 'edit-results', out, '--coast')
    for mode in ('development', 'evaluation', 'original', 'splice'):
        item = 'edit-' + mode
        source, extra, kind, suffix = captures, [], mode, '.jsonl'
        if mode == 'original':
            item, source, suffix = 'trace-station', native, '.json'
            extra = ['--cache', cache, '--manifest', normal]
        if mode == 'splice':
            item, source, kind = 'splice-gpu', native, 'splices'
            extra = ['--cache', cache, '--manifest', cut]
        run('edit_blends', 'blends-' + mode, base, out / (item + suffix), out / (item + '.log'),
            source, kind, *extra)
    for mode in ('development', 'evaluation', 'cut', 'splice', 'recordings', 'chain'):
        run('edit_actual', 'review-actual-' + mode, out, out, base, proposed, captures, study, cache, normal, cut, mode)
    for tag, options in [('onset', []), ('light', ['--lighting'])]:
        run('edit_onset', tag, 'score', study, cache, normal, base, proposed, *options, raw=True)
    run('edit_hue', 'chroma', 'sample', out, captures, study, cache, normal, cut)
    run('edit_hue', 'tint', 'tint', study, cache, normal, base, proposed, raw=True)
    run('edit_offsets', 'edit-offsets', 'score', native, cache, base, proposed, raw=True)
    run('edit_study', 'edit-effects', out, proposed, out)
    for result in ('edit-results.json', 'edit-effects.json'):
        require((out / result).read_bytes() == (HERE / result).read_bytes(), 'different ' + result)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for field in ('work', 'out', 'dd', 'dispatch', 'study', 'captures', 'cache', 'station', 'splices',
                  'history', 'layers', 'chain'):
        parser.add_argument(field, type=lambda s: Path(s).resolve())
    replay(**vars(parser.parse_args()))
