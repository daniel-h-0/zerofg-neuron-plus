#!/usr/bin/env bash
# Optional offline test. Requires the same tools as reel.py, no game clips.
set -euo pipefail
cd "$(dirname "$0")"
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT

"${CXX:-g++}" -std=c++17 -O2 -Wall -Wextra -Werror reel.cpp -o "$tmp/reel"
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
    def run(middle):
        scored = t/'scores.csv'
        out = subprocess.check_output([t/'reel', '43', str(factor), scored], input=a+middle+b)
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
    assert subprocess.run([t/'reel', '43', str(factor), t/'bad.csv'],
                          input=a+b[:100], capture_output=True).returncode != 0
PY

python3 -B reel.py "$tmp/player" --seconds 1 --clip 4 0 'Test clip' "$tmp/test.mp4"
test -s "$tmp/player/index.html"
test -s "$tmp/player/clip-1.mp4"
grep -q '"predicted": 45' "$tmp/player/clips.js"
if python3 -B reel.py "$tmp/short" --clip 2 0 'Too short' "$tmp/test.mp4" 2>/dev/null; then
    exit 1
fi
echo 'Gameplay example checks passed'
