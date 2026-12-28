"""Feed the same independent pairs to both frame generators."""
from contextlib import contextmanager
import hashlib
import importlib.util
from pathlib import Path
import struct
import subprocess
import sys

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from rim_replay import projected, recordings, require

SETS = ('original', 'axes', 'warm', 'textured', 'held', 'fresh-texture')
TUNE = ((182, 72, -40, 2), (187, -128, 64, 3), (192, 208, 96, 4),
        (197, -272, -110, 4), (202, 320, -144, 2), (207, -384, 176, 3))
HELD = ((217, 96, 55, 4), (222, -165, -85, 3), (227, 235, -127, 2), (232, 294, 156, 3),
        (237, -316, 106, 4), (242, 361, -164, 2), (247, -395, 14, 2), (252, 126, -185, 3))


def fixture(study):
    pins = {
        'turns/turns.py': 'dff9ff6c40c9c2f25d2c53c2b20c29dedf05fd0a1056a36e6f0b37834df5fada',
        'turns/render.cpp': '68422bd6b95c3a0b0564ad035d99ca94940e21278482b74b9a3a06b89029b4fc',
        'turns/crown.json': 'ffe92317b54a5ac4be3453183fdfc761ef772bfc601bd683fb7736c72e92fe59',
        'reflected/schedule.py': '583ba0c8c9740715be7909ea7c47e67aad7b8bb82eb0b8df0bebbfab956473ea',
    }
    for name, value in pins.items():
        require(hashlib.sha256((study / name).read_bytes()).hexdigest() == value, name)
    spec = importlib.util.spec_from_file_location('turns', study / 'turns/turns.py')
    turns = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(turns)
    return turns


def schedule(crown, height):
    for row in crown(height):
        yield 'crown', row['kind'], row['seed'], 'normal', row['sha256']
    for seed in (1, 6, 7, 11, 18, 22, 26, 30):
        yield 'wide', 'wide', seed, 'reverse', None
    for seed in range(180, 216, 5):
        yield 'camera', 'known', seed, 'mirror', None
        yield 'slats', 'known', seed + 1, 'mirror', None


def original(turns, program, h):
    for group, kind, seed, orientation, pin in schedule(turns.crown, h):
        gap = turns.spec(kind, seed)[-1]
        raw = turns.render(program, h, kind, seed, orientation)
        if pin:
            require(turns.digest(bytes((gap, seed)), *raw) == pin, 'changed Crown pair')
        a, b, t = [np.frombuffer(x, np.uint8).reshape(-1, h, h * 16 // 9, 4) for x in raw]
        yield dict(group=group, kind=kind, seed=seed, orientation=orientation), a[0], b[0], t


def axes(program, h, held):
    def render(seed, dx, roll, gap):
        raw = subprocess.check_output([program, str(seed), str(dx), str(roll), '0', str(gap)])
        require(raw[:2] == bytes((gap, seed)), 'turn header')
        return np.frombuffer(raw, np.uint8, offset=2).reshape(gap + 1, h, h * 16 // 9, 4)

    for seed, dx, spin, gap in (HELD if held else TUNE):
        require(seed % 5 == 2, 'unexpected pitch')
        k = ('still', 0, 0), ('yaw', dx, 0), ('roll', 0, spin), ('combined', dx, spin)
        for group, x, r in k:
            frames = render(seed, x, r, gap)
            if group == 'still':
                require(all(np.array_equal(frames[0], f) for f in frames), 'stationary')
                scene = frames[0]
            yield dict(group=group, seed=seed, dx=x, spin=r), frames[0], frames[1], frames[2:]
        # First change texture class. Then preserve the exact color
        # distribution while flipping the image. Both edits occur at once.
        end = render(seed + 1, 0, 0, 2)[0]
        for group, image in (('edit', end), ('mirror_edit', scene[:, ::-1].copy())):
            yield dict(group=group, seed=seed), scene, image, np.stack([image] * (gap - 1))


def warm(captures):
    # Use the same complete period choice on every recording.
    inputs = {}
    for name, start, _, a, b, mid, _ in recordings(captures):
        if start == 0:
            inputs.setdefault(len(mid) + 1, []).append((name, a, b, mid))
    for gap, rows in inputs.items():
        require(len(rows) == 20, 'clip count')
        for seed, (name, before, first, mid) in enumerate(rows):
            other, last, _, _ = rows[(seed + 7) % len(rows)]
            yield dict(group='warm', clip=name, seed=seed), before, first, mid
            for group, x in (('hard_edit', first), ('held', last)):
                yield dict(group=group, clip=other, seed=seed, reset=False), x, last, np.stack([last] * (gap - 1))


def records(name, h, folder, study, captures, textures):
    if name == 'warm':
        require(h == 720, 'recorded dimensions')
        yield from warm(captures)
    elif name in ('textured', 'fresh-texture'):
        seeds = range(16) if name == 'textured' else range(148, 164)
        for label, seed, _, a, b, t, layer in projected(textures, study / 'reflected', h, seeds):
            yield dict(group='textured_layer' if layer else 'textured', seed=seed, clip=label), a, b, t
    else:
        turns = fixture(study)
        program = turns.build(h, folder)
        if name == 'original':
            yield from original(turns, program, h)
        else:
            require(name in ('axes', 'held'), 'unknown set')
            yield from axes(program, h, name == 'held')


def build_neuron(study, h, folder):
    require(h in (720, 1080), 'height')
    tool = study / 'device/reference.sh'
    options = [tool, '-std=c++17', '-DRESIDENT_HEIGHT=' + str(h)]
    obj = folder / f'worker-{h}.o'
    program = folder / f'neuron-{h}'
    subprocess.run([*options, '-Dzr=after_zr', '-DARM=after', '-I', study.parent,
                    '-c', study / 'worker.cpp', '-o', obj], check=True)
    subprocess.run([*options, HERE / 'turn_neuron.cpp', obj, '-lz', '-o', program], check=True)
    return program


@contextmanager
def neuron(program, h):
    with subprocess.Popen([program], stdin=subprocess.PIPE, stdout=subprocess.PIPE) as proc:
        def run(a, b, reset, count):
            require(1 <= count <= 3 and a.shape == b.shape == (h, h * 16 // 9, 4)
                    and a.dtype == b.dtype == np.uint8, 'neuron pair')
            proc.stdin.write(struct.pack('<II', count, int(reset)))
            proc.stdin.write(a)
            proc.stdin.write(b)
            proc.stdin.flush()
            flags = struct.unpack('<i', proc.stdout.read(4))[0]
            data = proc.stdout.read(count * a.nbytes)
            require(flags >= 0 and len(data) == count * a.nbytes, 'short output')
            return flags, np.frombuffer(data, np.uint8).reshape(count, *a.shape)
        try:
            yield run
        finally:
            proc.stdin.close()
        require(not proc.stdout.read(1) and proc.wait() == 0, 'neuron exit')
