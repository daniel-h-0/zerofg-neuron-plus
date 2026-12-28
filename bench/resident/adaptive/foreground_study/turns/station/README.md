# Native Station camera histories

This is an offline comparison for ZeroFG. It uses the released Station
renderer at 1920 × 1080, 256 samples per pixel and 30 fps. It measures
interpolation using the native reference as the source. It does not
measure post-upscale accuracy, timing, game presentation or scanout.

## Inputs and replay

Use the released Station cache containing `station-still`, `station-pan`,
`station-walk`, `station-turn`, `station-brake` and `station-cut`. Each
contains `truth.rgba.zst`, `id.bin.zst` and `coverage.r8.zst`. The
checksums in `sources.json` cover the decoded native bytes. Recompression
does not affect identity. Motion vectors, depth and other reconstruction
inputs are never loaded. The manifests need only the RGBA files.

From this folder, set `cache` to that directory. Use an empty private
working area and the reference compiler check in
[the device replay notes](../../device/README.md) before comparing CRCs.
Python 3.10 or later, zstd and zlib development headers are required.
The commands use one processor and no GPU.

```bash
python3 -B -m unittest test_station
out=$(mktemp -d)
python3 -B station.py "$cache" "$out/records"
ref=../../device/reference.sh
"$ref" -std=c++17 -Wall -Wextra -Werror -DRESIDENT_HEIGHT=1080 -I../../.. generate.cpp -lz -o "$out/generate"
"$ref" -std=c++17 -Wall -Wextra -Werror measure.cpp -o "$out/measure"
python3 -B replay.py "$cache" "$out/records/packets.json" "$out/scores.csv" --tools "$out"
python3 -B summary.py "$out/records/packets.json" "$out/scores.csv"
```

The SHA-256 of `packets.json` must be
`fc730210d8d68b4983eb01ca8fc0d42778cee9b9c317a4870d564b26584c9257`.
It includes the ordered concatenation digest of both native endpoints,
then individual SHA-256 and CRC-32 values for A, B and each target.
For a separate implementation use `station.layout()` and
`station.frames(camera, cache)`. Never use `change` as a detector input.

Each camera has 24 native frames. For each stride of 1, 2 or 4 frames and
gap of 2, 3 or 4, take successive pairs separated by stride × gap frames,
beginning at frame zero. Native frames at each stride in between are
the targets. Reuse B as A for the next pair. Begin a new history when
the camera, stride or gap changes. The edit in `cut` occurs between
frames 11 and 12. The consumer receives the same sequence of calls
across that boundary. An inferred edit may reset its own history.

The two host programs communicate only with the Python driver. The
mode 70 process sees slot, phase count encoded by the gap, elapsed
nanoseconds and native endpoints. The scorer receives the withheld
pictures and labels after all estimates for a pair have been returned.
Only the precomputed checksums and target timing are shared across
implementations. The solver gets no target picture or label.

## Interpretation

Each of the 384 phases has nine scoring rows. HUD, vehicle, wire,
foliage, LED and remaining world partition the target. New HUD
(no coverage at either source) and vacated HUD (coverage at either
source but none at the target) are overlapping diagnostics. A nonzero
coverage byte counts as HUD. MAE divides summed RGB absolute error
by three times the pixel count. Severe means at least one absolute
channel error reaches 64. Temporal scores compare changes in the
prediction error across successive phases, including zero error at
both native anchors. Gradient scores compare the same error
horizontally and vertically on adjacent pixels.

Trio and Arch produced identical replay tables on this host. SHA-256
was `19643599402f35f07f3b271af7297db7d3bfe4e0bcb2fae3a58f71bb043f8160`.
The 54 histories include 52 first pairs without edits and two with
edits. Here cold and warm refer only to the 213 continuous pairs.

| Group | Pairs | Phases | Detected edits | RGB MAE | Severe RGB pixels |
|---|---:|---:|---:|---:|---:|
| Whole | 222 | 384 | 5 | 9.515024 | 53,604,508 |
| Continuous | 213 | 366 | 0 | 8.760527 | 45,440,595 |
| Continuous cold | 52 | 103 | 0 | 11.105734 | 17,078,723 |
| Continuous warm | 161 | 263 | 0 | 7.842062 | 28,361,872 |
| Cross edit | 9 | 18 | 5 | 24.856460 | 8,163,913 |
| Still | 37 | 64 | 0 | 0 | 0 |

All nine edit pairs see the same underlying change from different offsets
and periods. This is one event. It cannot establish general cut sensitivity
or support an assumption that a transition happened exactly at B.
Nearest-endpoint repeats use A for ties. This gives A at ×2, A/B at ×3
and A/A/B at ×4.

## Edit offsets and one-sided match support

For a second alignment check run `python3 -B offsets.py > "$out/offsets.json"`.
Use the same native cut clip. Each row starts with fresh history, selects
frames `start` and `stop`, and uses a stride of `dt` native frames. No
ordered endpoints overlap the original schedule. Some new endpoints
support two gap settings. The 116 rows comprise 87 distinct pairs and
228 targets, including 46 edit rows with 98 targets. The offset manifest
has SHA-256
`e96693b078dbc00a6c60eb2d287024c90b84eb519dd4a8068f53964af181a980`.

An offline detector trial reconsidered a strong scene-change signal
under a fixed overlay, with no valid camera or separate foreground,
sheet, projected or scroll path. It required uncorrelated inputs,
incompatible local derivatives, ordinary nonblank exposure and at
least one quarter of the grid passing the existing fine-match test.
The current scene test accepts regional motion evidence from either
direction in this case. The trial required both directions to reach
the same threshold, 12 votes when at least three fifths of the grid
matched and 40 otherwise.

The four additional scheduled edits were pairs 199, 205, 210 and
220, spanning three distinct endpoint pairs. Offset edits increased
from 32 to 37 of 46, adding rows 46, 70, 72, 73 and 75. No continuous
pair changed in either Station schedule. An additional 399 preselected
overlay controls with no existing cut also retained their decisions.

The table compares only the changed pairs. It scores nearest-endpoint
repeats in place of interpolation. Positive changes add severe errors.

| Alignment | Phases | RGB MAE | Severe RGB change | Severe temporal change | Severe gradient change |
|---|---:|---:|---:|---:|---:|
| Original | 8 | 26.31664 → 24.59001 | −16,615 | +1,252,667 | +353,210 |
| Offset | 10 | 23.91655 → 20.14022 | −600,193 | −851,882 | +337,336 |

The two original ×3 pairs lost RGB accuracy, as did offset row 70.
Repeating A in every phase lowered MAE to 17.80953 in the first group
but raised it to 26.55441 in the second. Neither policy knows the
hidden transition time. Keep the one-sided detector change out of
the worker pending independent edit sequences and a better temporal
result.

## Swapping moving cameras at two edit times

The splice schedule uses 72 three-pair histories. The four clips are
pan, walk, turn and brake. Every ordered camera change occurs once
at each gap of 2, 3 and 4 frames and each stride of 1 or 2. None uses
the Station cut clip. The 72 edited pairs have distinct endpoints. All
use the same underlying Station scene.

Each history starts on the first camera, switches to the second and
continues on it. The warmup and follow-up each provide one native
continuous interval. In the edited interval, the early reference
switches directly after A and all hidden pictures come from the B
camera. The late reference switches directly before B and all hidden
pictures come from the A camera. Both preserve the native speed on each
side, with identical inputs, cadence and history for the predictor.

Use the native replay tools and paths above. The schedule and packet
manifest have SHA-256 hashes
`5866df483d3e8772d34f9dcef559b6938d077e9e85fd78c27a82fbb4e60de838`
and `d85230b5752b17556976ec35c1e39d7a987acec90658d871f8f913c0516436b1`.
Each entry in `left`, `right`, `early` and `late` identifies a camera and
a zero-based native frame. These identifiers stay on the host.

```bash
python3 -B -m unittest test_splices
python3 -B splices.py > "$out/splice-layout.json"
python3 -B splices.py --original "$out/records/packets.json" > "$out/splice-packets.json"
python3 -B spliced_replay.py "$cache" "$out/splice-packets.json" "$out/splice-scores.csv" --tools "$out"
```

One run generates 432 pictures. The score file contains 144 warmup and
144 continuation phases. The 144 generated edit phases are scored against
both timings. Their comparison output, nearest-endpoint repeats with A
for ties, is also scored twice. It is a diagnostic available after the
event. No assumed edit is passed into detection and the two timings
never count as independent predictions. The `cut` field always describes
the actual worker decision.

For the 28 December 2026 mode 70 Fjord replay, 26 of the 72 swaps
triggered a cut. No warmup or follow-up triggered one. All 26 detected
edits repeated the expected endpoints. RGB MAE on the 144 native phases
before the edit was 11.911538 and after it was 12.144639.

| Hidden event | Worker MAE | Repeat MAE | Severe RGB change | Severe temporal change | Severe gradient change |
|---|---:|---:|---:|---:|---:|
| Early | 27.198313 | 29.914126 | +14,334,387 | +25,984,069 | +4,646,050 |
| Late | 25.378355 | 23.697925 | −756,196 | +8,649,855 | +3,228,227 |

For each row, select the `all` region and pool 144 phases. Changes are
nearest-endpoint repeats minus the worker. Enforcing all edits improved
mean error only for the late event, and increased severe temporal and
gradient errors on both. The visual cost of changing a cut decision
depends on the unknown event time as well as the two cameras.

The score file SHA-256 for that replay is
`e86d8b9ec19db5ce0513df1650c6c57659201d66801634996fdbf2de940cdf97`.
