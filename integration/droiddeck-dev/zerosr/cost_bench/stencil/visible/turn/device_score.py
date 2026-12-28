"""Verify and score paired process captures without device contact."""
import argparse
import csv
import hashlib
import json
import math
from pathlib import Path
from statistics import median

PACKET = '8a30a66feb12b7fb3f66ffbc72e75dc7bb4ef1295f3b58455b3a90d1a5f6463f'
MANIFEST = 'd3b4a0ed162f00fecea799a447f82ca6ed0771061b18c7548d010b4e35e5fa27'
MODULES = '9bd00a3125caa630dd66bd6b9bd9ef3fb9fc84b02ea17bf1ca0b2bd67f328bcb'
METRICS = ('rgb', 'severe', 'gradient', 'bad_gradient', 'temporal', 'bad_temporal', 'amplitude', 'reference')
FILTERED_MANIFEST = 'a36873425e4a4e875921af71228d9044b37955aa3b10139645f4b0732acbd00e'
FILTERED_MODULES = '59692ca85ff30e5aa85e0433aac7ca7b64c26da080697e798df16b61800c07ae'
CELLS = (('system', 720), ('turnip', 1080), ('turnip', 720), ('system', 1080))
ARMS = ('current', 'arc')


def require(condition, message):
    if not condition:
        raise ValueError(message)


def signed(file, digest):
    raw = file.read_bytes()
    require(hashlib.sha256(raw).hexdigest() == digest, 'changed ' + file.name)
    return raw


def collect(rows, packets, driver, h):
    expected = [(item, phase, r) for item in packets for phase in range(1, item['gap']) for r in range(8)]
    quality, timing = {}, {}
    for row, (item, phase, r) in zip(rows, expected, strict=True):
        i = item['id']
        require([int(row[k]) for k in ('driver', 'height', 'id', 'gap', 'phase', 'round')]
                == [driver, h, i, item['gap'], phase, r], 'record ordering')
        require([row[k] for k in ('a', 'b', 'target')] == [item['a'], item['b'], item['target'][phase - 1]],
                'source or truth mismatch')
        q = dict(crc=row['crc'], equals_a=int(row['equals_a']), equals_b=int(row['equals_b']),
                 **{k: int(row[k]) for k in METRICS})
        require(q['reference'] == item['current']['scores'][phase - 1]['reference'], 'reference contrast')
        require(quality.setdefault((i, phase), q) == q, 'unstable pixels')
        t = float(row['ms']), float(row['record_ms'])
        require(all(math.isfinite(v) and v > 0 for v in t), 'timestamp')
        require(timing.setdefault((i, r), t) == t, 'group time counted per interior')
    return quality, timing


def measured(folder, packets, modules, files, backend, h, pos, arm):
    base = folder / f'{backend}-{h}-{pos}-{arm}'
    info = json.loads(base.with_suffix('.json').read_text())
    require(info['app'] == files[f'{arm}-{h}'] and info['driver'] == backend and info['result'] == 0, 'binary identity')
    log = base.with_suffix('.err').read_text().splitlines()
    driver, version = (8, 2150252597) if backend == 'system' else (18, 109457507)
    require(any(line.startswith(f'driver={driver} version={version} ') for line in log), 'unqualified driver')
    seen = {s[7:] for s in log if s.startswith('module=')}
    direct = ('df_cam', 'df_clean_t_rgba8', 'df_final_rgba8', 'df_final_phase_rgba8')
    require(not seen.intersection(modules['ordinary'].values()) and all(modules['base'][k] in seen for k in direct),
            'wrong branch')
    extra = set(modules['arc'].values())
    require(seen & extra == (extra if arm == 'arc' else set()), 'camera modules')
    start, = [float(s.partition('=')[2]) for s in log if s.startswith('create_resize_ms=')]
    with base.with_suffix('.csv').open() as stream:
        images, times = collect(csv.DictReader(stream), packets, driver, h)
    return dict(start=start, images=images, times=times)


def summarize(values):
    return round(median(values), 6)


def cell(folder, packets, modules, files, backend, h, reverse):
    sequence = ARMS[::-1] if reverse else ARMS
    runs = {arm: [] for arm in ARMS}
    for pos, arm in enumerate(sequence + sequence[::-1]):
        runs[arm].append(measured(folder, packets, modules, files, backend, h, pos, arm))
    image = {}
    for arm in ARMS:
        a, b = runs[arm]
        require(a['images'] == b['images'], 'unstable fresh process')
        image[arm] = a['images']
    losses, surprises, changed, costs = [], [], [], []
    for item in packets:
        i, gap = item['id'], item['gap']
        observations = []
        for phase in range(1, gap):
            key = (i, phase)
            a, b = [image[arm][key] for arm in ARMS]
            different = a != b
            if different != item['changed']:
                surprises.append(key)
            if different:
                changed.append(key)
                worse = [field for field in METRICS[:6] if b[field] > a[field]]
                if worse:
                    losses.append((key, worse))
            observations.append(different)
        kind = ('rescued' if any(observations) else 'edit' if item['cut'] and 'edit' in item['group']
                else 'rejected' if item['cut'] else 'ordinary')
        entry = dict(id=i, group=item['group'], seed=item['seed'], gap=gap, kind=kind)
        for arm in ARMS:
            t = [r['times'][i, k] for r in runs[arm] for k in range(1, 8)]
            entry[arm] = dict(ms=summarize(v[0] for v in t), record_ms=summarize(v[1] for v in t),
                              first_ms=summarize(r['times'][i, 0][0] for r in runs[arm]))
        entry['delta'] = round(entry['arc']['ms'] - entry['current']['ms'], 6)
        costs.append(entry)
    scores = {}
    for arm in ARMS:
        stats = {k: sum(image[arm][key][k] for key in changed) for k in METRICS}
        pixels = h * (h * 16 // 9) * len(changed)
        if pixels:
            stats['mae'] = round(stats['rgb'] / (3 * pixels), 6)
        stats['startup'] = [r['start'] for r in runs[arm]]
        scores[arm] = stats
    normalized = {arm: sorted(image[arm].items()) for arm in ARMS}
    image_hash = hashlib.sha256(json.dumps(normalized, sort_keys=True, separators=(',', ':')).encode()).hexdigest()
    digest = hashlib.sha256()
    for arm in ARMS:
        for r in runs[arm]:
            for k in ('times', 'images'):
                digest.update(json.dumps(sorted(r[k].items()), separators=(',', ':'), sort_keys=True).encode())
    return dict(backend=backend, height=h, phases=len(image['current']), changed=len(changed), scores=scores,
                costs=costs, losses=losses, surprises=surprises, images=image_hash, sha256=digest.hexdigest())


def analyze(folder, *, filtered=False):
    manifest, module_pin = (FILTERED_MANIFEST, FILTERED_MODULES) if filtered else (MANIFEST, MODULES)
    files = {name: digest for digest, name in
             (line.split() for line in signed(folder / 'SHA256SUMS', manifest).decode().splitlines())}
    packets = json.loads(signed(folder / 'arc3-packet.json', PACKET))
    modules = json.loads(signed(folder / 'arc3-modules.json', module_pin))
    return [cell(folder, packets[str(h)], modules, files, backend, h, pos % 2)
            for pos, (backend, h) in enumerate(CELLS)]


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('folder', type=Path)
    parser.add_argument('--filtered', action='store_true', help='require the cost-filtered build')
    print(json.dumps(analyze(**vars(parser.parse_args())), indent=2))
