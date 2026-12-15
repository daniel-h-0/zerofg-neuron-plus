#!/usr/bin/env bash
# Optional offline test. Requires the same tools as reel.py, no game clips.
set -euo pipefail
cd "$(dirname "$0")"
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT

"${CXX:-g++}" -std=c++17 -O2 -Wall -Wextra -Werror -I ../bench/resident reel.cpp -o "$tmp/reel"
ffmpeg -v error -f lavfi -i testsrc2=size=640x360:rate=60 -frames:v 61 \
    -c:v libx264 -pix_fmt yuv420p "$tmp/test.mp4"
ffmpeg -v error -i "$tmp/test.mp4" -vf scale=1280:720 -frames:v 5 \
    -f rawvideo -pix_fmt rgba "$tmp/test.rgba"

python3 - "$tmp" <<'PY'
import csv
from pathlib import Path
import subprocess
import sys

t = Path(sys.argv[1])
src = (t/'test.rgba').read_bytes()
pitch = 1280*4
size = pitch*720
assert len(src) == 5*size
a, b = src[:size], src[-size:]
for factor in (2, 3, 4):
    def run(middle, mode=43):
        scored = t/'scores.csv'
        out = subprocess.check_output([t/'reel', str(mode), str(factor), scored], input=a+middle+b)
        assert len(out) == (factor+1)*3*size
        with scored.open() as f:
            rows = list(csv.DictReader(f))
        assert [int(row['index']) for row in rows] == list(range(1, factor))
        def panel(index):
            return b''.join(out[pos:pos+pitch] for pos in range(index*pitch, len(out), 3*pitch))
        assert panel(0) == a*factor+b
        assert panel(2) == a+middle+b
        result = panel(1)
        assert result[:size] == a and result[-size:] == b
        return result, [int(row['output']) for row in rows]
    # Changing every withheld image must change the scores but leave the
    # rendered sequence unchanged, including both real endpoints.
    pictures, scores = run(src[size:size*factor])
    other, new_scores = run(bytes((factor-1)*size))
    assert pictures == other and scores != new_scores

    # The 2x2 video must contain both independent renders and exactly the
    # same held inputs and references, in the positions the player expects.
    middle = src[size:size*factor]
    compare, baseline = run(middle, 37)
    merged = subprocess.check_output(
        [t/'reel', '43', str(factor), t/'dual.csv', '37', t/'details'], input=a+middle+b)
    assert len(merged) == (factor+1)*4*size
    for k in range(factor+1):
        strip = merged[k*4*size:(k+1)*4*size]
        for p, expected in enumerate((a*factor+b, pictures, a+middle+b, compare)):
            start = (p//2)*2*size + (p%2)*pitch
            actual = b''.join(strip[i:i+pitch] for i in range(start, start+2*size, 2*pitch))
            assert actual == expected[k*size:(k+1)*size]
    with (t/'dual.csv').open() as f:
        dual = list(csv.DictReader(f))
    assert [int(r['baseline']) for r in dual] == baseline
    assert [int(r['output']) for r in dual] == scores
    with (t/'details').open('rb') as f:
        while line := f.readline():
            index, x, y, w, h, old, new = map(int, line.split())
            assert 0 < index < factor and (w,h) == (128,72) and old != new
            rgb = [bytearray(), bytearray(), bytearray()]
            for row in range(y, y+h):
                pos = index*size + row*pitch + 4*x
                for dest, data in zip(rgb, (compare, pictures, a+middle+b)):
                    chunk = f.read(3*w)
                    for c in range(3):
                        assert chunk[c::3] == data[pos+c:pos+4*w:4]
                    dest.extend(chunk)
            for expected, view in zip((old, new), rgb[:2]):
                assert sum(abs(a-b) for a,b in zip(view, rgb[2])) == expected
    assert subprocess.run([t/'reel', '43', str(factor), t/'bad.csv'],
                          input=a+b[:100], capture_output=True).returncode != 0
PY

python3 -B reel.py "$tmp/player" --seconds 1 --clip 4 0 'Test clip' "$tmp/test.mp4"
test -s "$tmp/player/index.html"
test -s "$tmp/player/clip-1.mp4"
grep -q '"predicted": 45' "$tmp/player/clips.js"
python3 -B reel.py "$tmp/copy" --local-copy --seconds 1 --clip 4 0 'Test clip' "$tmp/test.mp4"
cmp "$tmp/player/clip-1.csv" "$tmp/copy/clip-1.csv"
cmp "$tmp/player/clips.js" "$tmp/copy/clips.js"
for name in player copy; do
    ffmpeg -v error -xerror -i "$tmp/$name/clip-1.mp4" -f framemd5 "$tmp/$name.md5"
done
cmp "$tmp/player.md5" "$tmp/copy.md5"
python3 -B - "$tmp/test.mp4" <<'PY'
from pathlib import Path
import sys
from unittest.mock import patch
import reel

source = Path(sys.argv[1])
expected = reel.digest(source)
with reel.recording(source, None) as direct:
    assert direct == source
with reel.recording(source, expected) as local:
    assert local != source and reel.digest(local) == expected
assert not local.exists()
def corrupt(src, dest):
    global target
    target = dest
    data = bytearray(src.read_bytes())
    data[-1] ^= 1
    dest.write_bytes(data)
with patch.object(reel.shutil, 'copyfile', corrupt):
    try:
        with reel.recording(source, expected):
            raise AssertionError("accepted a same-size corrupt copy")
    except ValueError as err:
        assert "differs from recording" in str(err)
    assert not target.exists() and reel.digest(source) == expected
PY
python3 -B reel.py "$tmp/dual" --seconds 1 --engine .. --compare 37 --clip 4 0 'Comparison' "$tmp/test.mp4"
grep -q '"compare": 37' "$tmp/dual/clips.js"
test -s "$tmp/dual/clip-1-gain.png"
test -s "$tmp/dual/clip-1-loss.png"
if python3 -B reel.py "$tmp/short" --clip 2 0 'Too short' "$tmp/test.mp4" 2>/dev/null; then
    exit 1
fi
echo 'Gameplay example checks passed'
