"""look.py OUT.png ROOT SEQUENCE FRAME x,y,w,h ZOOM ARM ...: the same crop from each arm, beside the truth, labelled."""
import sys
from pathlib import Path
import numpy as np
from PIL import Image, ImageDraw
out, root, seq, f, box, zoom, *arms = sys.argv[1:]
f, zoom, (x, y, w, h) = int(f), int(zoom), map(int, box.split(',')); root = Path(root); tiles = []
for a in arms:
    if a == 'in':
        m = np.memmap(root / 'seq' / seq / 'in.rgba', np.uint8, 'r').reshape(-1, 720, 1280, 4)[f][..., :3]
        t = Image.fromarray(m[y * 2 // 3:(y + h) * 2 // 3, x * 2 // 3:(x + w) * 2 // 3])
    else:
        p = root / 'seq' / seq / 'truth.rgba' if a == 'truth' else root / 'out' / seq / f'{a}.rgba'
        t = Image.fromarray(np.memmap(p, np.uint8, 'r').reshape(-1, 1080, 1920, 4)[f][y:y + h, x:x + w, :3])
    t = t.resize((w * zoom, h * zoom), Image.NEAREST); ImageDraw.Draw(t).text((5, 3), a, fill=(255, 255, 0), stroke_width=2, stroke_fill=(0, 0, 0), font_size=18); tiles.append(t)
n = 2 if len(tiles) in (2, 4) else 3; W, H = tiles[0].size; s = Image.new('RGB', (n * W, -(-len(tiles) // n) * H))
for i, t in enumerate(tiles): s.paste(t, (i % n * W, i // n * H))
s.save(out)
