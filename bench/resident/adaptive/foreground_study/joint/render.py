#!/usr/bin/env python3
"""Make a time-aligned sparse reference from temporal_bench, checking all observed inputs."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile

PHASES = ((-.125, -.375), (.375, -.125), (-.375, .125), (.125, .375))


def digest(path):
    with path.open('rb') as data:
        return hashlib.file_digest(data, 'sha256').hexdigest()


def ticks(frames, warm, rate):
    return [t for t in range((frames-1)*rate+1)
            if t % rate == 0 or (t >= rate*warm and
                                 (rate != 12 or t % 3 == 0 or t % 4 == 0))]


def oracle(source, warm, rate):
    # The full renderer samples animation in seconds, except the HP text,
    # blink cadence and jitter phase which advance once per real endpoint.
    # Keep them at source cadence. Retain only data the scorer consumes.
    text = source.read_text()
    loop = 'for (int f = 0; f < frames + tail; f++) {'
    skip = 'f % 3 && f % 4' if rate == 12 else 'false'
    changes = {
        loop: loop + f"""
        if (f > frames - {rate} || (f % {rate} && (f < {warm*rate} || ({skip})))) continue;""",
        '87 - tick / 8': f'87 - tick / {rate*8}',
        '(tick / 3) % 2': f'(tick / {rate*3}) % 2',
        'int pid = f & 3;': f'int pid = (f / {rate}) & 3;',
        'fwrite(hf.data(), 2, hf.size(), ff);': '',
        'fwrite(instances.data(), 4, no, surfaces);': '',
    }
    for original, new in changes.items():
        if text.count(original) != 1:
            raise ValueError(f'unrecognized temporal_bench expression {original!r}')
        text = text.replace(original, new)
    return text


def make(source, textures, output, *, size, height, frames, warm, rate, fps, scene, seed, hud,
         pattern, reference=None, direct=None):
    if not 0 <= warm < frames - 1 <= 127 or fps <= 0:
        raise ValueError('invalid frame count, warm-up or cadence')
    width = height * 16 // 9
    iw, ih = map(int, size.split('x'))
    if not (64 <= iw <= width and 64 <= ih <= height and (iw, ih) != (width, height)):
        raise ValueError('expected smaller input size')
    inputs = iw * ih * 4
    sequence = ticks(frames, warm, rate)
    world, path = scene.split('_')
    if path not in ('walk', 'turn', 'strafe', 'pan', 'rest'):
        raise ValueError('the selected path is not qualified for subframe reference timing')
    if output.exists() or output.is_symlink():
        raise FileExistsError(output)
    with tempfile.TemporaryDirectory(dir=output.parent) as name:
        work = Path(name)
        code, binary, raw = work / 'render.cpp', work / 'oracle', work / 'output'
        code.write_text(oracle(source, warm, rate))
        raw.mkdir()
        compiler = os.environ.get('RENDER_CXX', 'g++')
        subprocess.run([compiler, '-std=c++17', '-O2', code,
                        '-o', binary, '-lEGL', '-lGL'], check=True)
        subprocess.run([binary, textures, raw, world, path, str(rate * frames),
                        f'in={size}', f'out={width}x{height}', f'fps={fps*rate}',
                        f'seed={seed}', 'spp=64', 'truth=1', 'witness=1',
                        f'hud={hud}', f'pattern={pattern}'], check=True)
        for key, length in {'in.rgba': inputs, 'truth.rgba': 4*width*height,
                            'id.bin': width*height, 'coverage.r8': width*height}.items():
            if (raw / key).stat().st_size != len(sequence)*length:
                raise ValueError(f'wrong output length {key}')
        if direct:
            observed = work / 'direct'
            observed.mkdir()
            subprocess.run([direct.resolve(strict=True), textures, observed, world, path, str(frames),
                            f'in={size}', f'out={width}x{height}', f'fps={fps}', f'seed={seed}',
                            'truth=0', f'hud={hud}', f'pattern={pattern}'], check=True)
        labels = (raw / 'labels.txt').read_text().splitlines()
        original = (reference / 'labels.txt').read_text().splitlines() if reference else None
        if len(labels) != len(sequence) or (original is not None and len(original) != frames):
            raise ValueError('incomplete reference timing')
        with (raw / 'in.rgba').open('rb') as src, (work / 'observed.rgba').open('xb') as dst, \
                (work / 'observed.txt').open('x') as annotated:
            for k, tick in enumerate(sequence):
                frame = src.read(inputs)
                if tick % rate:
                    continue
                i = tick // rate
                index, phase, dx, dy = labels[k].split()
                offset = PHASES[i % 4] if pattern == 'rgss' else (0., 0.)
                if int(index) != tick or int(phase) != i % 4 or (float(dx), float(dy)) != offset:
                    raise ValueError(f'bad real phase at observation {i}')
                label = f'{i} {phase} {dx} {dy}'
                if reference:
                    if original[i].split() != label.split() or (reference / f'in_{i:02d}.rgba').read_bytes() != frame:
                        raise ValueError(f'input mismatch at observation {i}')
                print(label, file=annotated)
                dst.write(frame)
        (work / 'observed.rgba').replace(raw / 'in.rgba')
        (work / 'observed.txt').replace(raw / 'labels.txt')
        if direct:
            for key in ('in.rgba', 'labels.txt'):
                if digest(observed / key) != digest(raw / key):
                    raise ValueError(f'independent real render does not match {key}')
        for key in ('flow.bin', 'instance.u32'):
            (raw / key).unlink()
        info = dict(height=height, frames=frames, size=size, rate=rate, fps=fps, warm=warm,
                    scene=scene, seed=seed, pattern=pattern, hud=hud, ticks=sequence,
                    source_sha256=digest(source), oracle_sha256=digest(code),
                    compiler=compiler, reference_verified=bool(reference),
                    direct_sha256=digest(direct) if direct else None,
                    textures={p.name: digest(p) for p in sorted(textures.glob('*.rgba'))},
                    sha256={p.name: digest(p) for p in sorted(raw.iterdir())})
        (raw / 'manifest.json').write_text(json.dumps(info, indent=2) + '\n')
        raw.rename(output)
        print('verified', frames, 'observations', len(sequence), 'targets including endpoints', output)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('source', type=Path, help='temporal_bench/render.cpp with HUD coverage and blink support')
    p.add_argument('textures', type=Path)
    p.add_argument('output', type=Path)
    p.add_argument('--reference', type=Path, help='optional independent real in_NN.rgba and labels.txt')
    p.add_argument('--direct', type=Path, help='normal temporal_bench renderer for a second real render')
    p.add_argument('--size', required=True)
    p.add_argument('--height', type=int, choices=[720, 1080], required=True)
    p.add_argument('--frames', type=int, default=24)
    p.add_argument('--warm', type=int, default=14)
    p.add_argument('--rate', type=int, choices=[2, 3, 4, 12], required=True)
    p.add_argument('--fps', type=int, required=True)
    p.add_argument('--scene', required=True)
    p.add_argument('--seed', type=int, required=True)
    p.add_argument('--hud', choices=['fixed', 'hidden', 'blink', 'shifted'], default='fixed')
    p.add_argument('--pattern', choices=['rgss', 'off'], default='rgss')
    make(**vars(p.parse_args()))


if __name__ == '__main__':
    main()
