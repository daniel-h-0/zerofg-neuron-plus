"""Build a run.py clip with an independent foreground added after SR. Requires NumPy."""
import argparse
import json
from pathlib import Path
import tempfile

from score import digest, endpoints, fixture, schedule

KINDS = ('slats', 'glass', 'faint', 'cross', 'cut', 'blind')


def compose(frame, tick, rate, kind, variant):
    """Add the layer at a real or held-out tick relative to the first scored real."""
    import numpy as np

    if kind not in KINDS or variant not in (0, 1) or rate <= 0:
        raise ValueError('invalid occluder')
    h, w = frame.shape[:2]
    if h not in (720, 1080) or frame.shape != (h, h*16//9, 4) or frame.dtype != np.uint8:
        raise ValueError('expected a resident RGBA8 frame')
    image, owners = frame.copy(), np.zeros((h, w), dtype=np.uint8)
    slats = kind in ('slats', 'blind')
    # Evaluate every target on the same time axis as the two inputs.
    direction = 1 - 2 * variant
    width = w // (3 if kind == 'cross' else 4 if slats else 8)
    speed = 47 if kind == 'cross' else 6 if slats else 3
    stamped = tick - 4 * rate
    cx = w // 2 + direction * (w // 10 + stamped * speed // rate)
    top = h // 6 + (3 if variant else -2) * stamped // rate
    bottom = top + h * 2 // 3
    left = cx - width // 2
    right = left + width
    if kind == 'cut' and stamped > 0:
        left = right = 0
    col = slice(max(0, left), min(w, right))
    row = slice(max(0, top), min(h, bottom))
    if col.start < col.stop and row.start < row.stop:
        y, x = np.ogrid[row, col]
        u, v = x - left, y - top
        if slats:
            stripe = (u + v // 28) % 18
            body = (stripe < 6) | (v % 119 < 8)
            owners[row, col] = np.where(body, 2, 1)
            color = np.where(stripe < 3, 56, 208)
        else:
            pad = (v // 15 % 6) * 2
            body = (u >= pad) & (u < width - pad)
            owners[row, col][body] = {'glass': 3, 'faint': 4}.get(kind, 5)
            grain = (u // 6 * 37 + v // 7 * 41) % 73
            color = 110 + grain // 5 if kind == 'faint' else 60 + grain + (u * 53 // width)
        weight = 15 if kind == 'glass' else 13 if kind == 'faint' else 16
        for c in range(3):
            channel = image[row, col, c]
            donor = color + c * (1 if kind == 'faint' else 13)
            value = ((16 - weight) * channel.astype('i4') + weight * donor + 8) // 16
            channel[body] = value[body]
    # A separate screen-fixed layer crosses the moving edges. Its
    # opaque strokes have translucent surrounds. Blind removes it.
    if not (kind == 'blind' and stamped > 0):
        left, top = w // 2 + direction * w // 10 - 115, h * 5 // 9
        row, col = slice(top, top + 65), slice(left, left + 230)
        y, x = np.ogrid[:65, :230]
        ink = ((x // 4 % 3 == 1) & (y // 6 % 4 <= 2)) | ((x + 3*y) % 51 < 2)
        alpha = np.where(ink, 8, 5)
        owners[row, col] = 6
        for c in range(3):
            channel = image[row, col, c]
            color = np.where(ink, 220 - c*20, 31 + c*23)
            channel[:] = (alpha * color + (8 - alpha) * channel + 4) // 8
    return image, owners


def expose(owners, earlier, later):
    """Single out currently visible background covered in either real."""
    def covered(ids):
        return (ids >= 2) & (ids <= 5)
    owners[(owners < 2) & (covered(earlier) | covered(later))] = 7


def stage(source, colors, output, gap, kind, variant):
    import numpy as np

    if output.exists() or output.is_symlink():
        raise FileExistsError(output)
    info = fixture(source)
    path, meta = endpoints(colors, source, info, None)
    if meta['coverage']['corrections'] != info['frames']:
        raise ValueError('incomplete correction coverage')
    steps = list(schedule(info, gap))
    h = info['height']
    shape = (h, h*16//9, 4)
    real = np.memmap(path, mode='r', dtype='u1', shape=(info['frames'], *shape))
    truth = np.memmap(source/'truth.rgba', mode='r', dtype='u1', shape=(len(info['ticks']), *shape))
    rate, warm = info['rate'], info['warm']

    def layer(frame, tick):
        return compose(frame, tick-warm*rate, rate, kind, variant)

    with tempfile.TemporaryDirectory(dir=output.parent) as work:
        folder = Path(work)/'clip'
        folder.mkdir()
        raw, labels = folder/'frames.rgba', folder/'labels.bin'
        with raw.open('xb') as pixels, labels.open('xb') as masks:
            for t, phase, index, left, right in steps:
                if not phase:
                    if t == warm:
                        image, owners = layer(real[t], t*rate)
                    else:
                        image, owners = following
                    if t + 1 < info['frames']:
                        following = layer(real[t+1], (t+1)*rate)
                    previous = owners
                else:
                    image, owners = layer(truth[index], info['ticks'][index])
                    expose(owners, previous, following[1])
                pixels.write(image)
                masks.write(owners)
        key = f'{kind}_{variant}_x{gap}'
        manifest = {key: dict(height=h, frames=len(steps), rgba=raw.name, rgba_sha256=digest(raw),
                              labels=labels.name, labels_sha256=digest(labels))}
        details = dict(gap=gap, variant=variant, kind=kind, source=meta, warm=warm, rate=rate)
        (folder/'manifest.json').write_text(json.dumps(manifest, indent=2)+'\n')
        (folder/'input.json').write_text(json.dumps(details, indent=2)+'\n')
        folder.rename(output)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('colors', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--kind', required=True, choices=KINDS)
    parser.add_argument('--gap', required=True, type=int, choices=(2, 3, 4))
    parser.add_argument('--variant', type=int, default=0, choices=(0, 1))
    args = parser.parse_args()
    stage(args.source, args.colors, args.output, args.gap, args.kind, args.variant)
