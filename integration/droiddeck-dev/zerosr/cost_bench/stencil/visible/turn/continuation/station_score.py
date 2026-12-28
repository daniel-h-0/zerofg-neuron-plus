"""Compare native Station histories using only the two bracketing frames in each solver."""
import argparse
from contextlib import ExitStack
import csv
import hashlib
import importlib.util
import json
from pathlib import Path
import sys
import tempfile
import zlib

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from device_score import signed
from turn_score import REFERENCE, CANDIDATE, control_score, renderer, metrics, require, sha

PACKETS = 'fc730210d8d68b4983eb01ca8fc0d42778cee9b9c317a4870d564b26584c9257'
TOOLS = 'c084a0a91f517365610f257fdc79128ad6e949047f92ef82d4f7dc7c68258c22'
NEURON = '19643599402f35f07f3b271af7297db7d3bfe4e0bcb2fae3a58f71bb043f8160'
PIXELS = 1920 * 1080
FIELDS = ('rgb', 'severe', 'bad_gradient', 'bad_temporal')


def packets(source, cache, manifest):
    path = source / 'station.py'
    signed(path, TOOLS)
    spec = importlib.util.spec_from_file_location('_station', path)
    station = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(station)
    inputs = json.loads(signed(manifest, PACKETS))
    for name in station.CAMERAS:
        frames = [np.frombuffer(p, 'u1').reshape(1080, 1920, 4) for p in station.frames(name, cache)]
        for row in inputs:
            if row['camera'] != name:
                continue
            a, b = frames[row['left']], frames[row['right']]
            truth = [frames[k] for k in row['targets']]
            h = hashlib.sha256(a)
            h.update(b)
            require(h.hexdigest() == row['endpoints_sha256'], 'wrong interval')
            for check, frame in zip(row['rgbas'], (a, b, *truth), strict=True):
                require(check['sha256'] == sha(frame) and check['crc'] == f'{zlib.crc32(frame):08x}', 'wrong frame')
            yield row, a, b, truth


def run(source, cache, manifest, reference, camera):
    with ExitStack() as stack:
        scorer = control_score.scorer(Path(stack.enter_context(tempfile.TemporaryDirectory())))
        mark = stack.enter_context(renderer(reference / 'replay/fg-1080', 'mark', REFERENCE))
        arc = stack.enter_context(renderer(camera / 'replay/fg-1080', 'control', CANDIDATE))
        for row, a, b, truth in packets(source, cache, manifest):
            request = a, b, row['slot'] == 0, len(truth)
            frame = mark(*request).copy()
            alpha = frame[0, 0, 0, 3]
            require(alpha in (0, 255) and (frame[..., 3] == alpha).all(), 'ambiguous marker')
            frame[..., 3] = 255
            require(np.array_equal(frame, arc(*request)), 'changed camera output')
            yield dict(id=row['id'], autoCut=bool(alpha == 0), output=sha(frame), scores=metrics(scorer, a, b, truth, frame))


def stats(rows):
    result = dict(pairs=len(rows), phases=sum(len(row['scores']) for row in rows),
                  detected=sum(row['autoCut'] for row in rows))
    require(result['phases'] > 0, 'empty result')
    for key in FIELDS:
        result[key] = sum(m[key] for entry in rows for m in entry['scores'])
    result['mae'] = round(result['rgb'] / (3 * PIXELS * result['phases']), 6)
    return result


def summary(rows, manifest, scores):
    expected = json.loads(signed(manifest, PACKETS))
    signed(scores, NEURON)
    require(len(rows) == len(expected) == 222, 'incomplete Station coverage')
    matched = []
    with scores.open(newline='') as stream:
        data = iter(row for row in csv.DictReader(stream) if row['zone'] == 'all')
        for row, packet in zip(rows, expected, strict=True):
            require(row['id'] == packet['id'], 'packet identity')
            other = dict(id=row['id'], scores=[])
            require(len(row['scores']) == packet['gap'] - 1, 'partial GPU output')
            for phase, target in enumerate(packet['rgbas'][2:], 1):
                r = next(data)
                require(int(r['id']) == row['id'] and int(r['phase']) == phase
                        and int(r['pixels']) == PIXELS and r['crc_truth'] == target['crc']
                        and [r['crc_a'], r['crc_b']] == [p['crc'] for p in packet['rgbas'][:2]], 'unmatched Neuron+')
                other['scores'].append(dict(rgb=int(r['rgb']), severe=int(r['severe']),
                                            bad_gradient=int(r['edges']), bad_temporal=int(r['flicker'])))
                require(other.setdefault('autoCut', bool(int(r['flags']) & 8)) == bool(int(r['flags']) & 8),
                        'inconsistent cut marker')
            matched.append(other)
        require(next(data, None) is None, 'extra Neuron+ output')
    groups = dict(all=lambda p: True, continuous=lambda p: not p['change'], edit=lambda p: p['change'],
                  warm=lambda p: p['slot'] and not p['change'], cold=lambda p: not p['slot'] and not p['change'])
    for camera in ('still', 'pan', 'walk', 'turn', 'brake', 'cut'):
        groups[camera] = lambda p, camera=camera: p['camera'] == camera
    result = {name: {arm: stats([r for r in records if pred(expected[r['id']])])
                     for arm, records in [('gpu', rows), ('neuron', matched)]} for name, pred in groups.items()}
    result['sha256'] = hashlib.sha256(json.dumps(rows, sort_keys=True, separators=(',', ':')).encode()).hexdigest()
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('source', 'cache', 'manifest', 'reference', 'camera', 'scores'):
        parser.add_argument(key, type=Path)
    parser.add_argument('--per-pair', type=Path)
    options = parser.parse_args()
    detail = vars(options).pop('per_pair')
    table = vars(options).pop('scores')
    rows = list(run(**vars(options)))
    summary_data = summary(rows, options.manifest, table)
    if detail:
        with detail.open('x') as f:
            for row in rows:
                print(json.dumps(row), file=f)
    print(json.dumps(summary_data, indent=2))
