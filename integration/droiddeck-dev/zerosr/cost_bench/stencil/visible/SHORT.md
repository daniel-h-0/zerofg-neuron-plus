# Reusing GPU samples at the boundary

Every trial here starts from the same pinned shaders in the [boundary
study](README.md). The exact clamp shortcuts and the experimental
color decisions have different acceptance criteria. Any changed pixel
rejects a claim of exact acceleration. Assess the color rules separately
on known truth and on difficult scenes.

## Texture decisions

`ahead` moves the texture and cycle tests before the two sharp samples.
The correction still uses the sharpened colors and their original
difference limiter. The software trial reproduced every output and
score from `detail` for the 150 projected phases on the remaining
0–95 seeds and 240 phases from eight real recordings. The recordings
consist of the first five complete intervals per factor in `b_pan_r1`,
`b_walk_r1`, `c_walk_r1`, `f_level_r1`, `f_turn_r1`, `h1_r1`,
`sky13walk` and `aceapproach`. These sequences deliberately include
observed regressions. The raw files stay private.

Four additional variants change the evidence used in that decision.

* `axis` takes one sample per endpoint along the dominant direction
  of motion, four pixels from the origin.
* `foot` reuses the mean of the three channel ranges in each 2×2
  clamp footprint. Both means must exceed 0.016 and one must exceed
  0.05. It measures texture at the two warped positions.
* `cached` starts from `foot` and uses motion already read at the
  opposite origin for the inverse test.
* `spread` starts from `foot` and accepts a visible footprint whose
  mean range exceeds 0.08, regardless of the clipped one.

| Test | Real wins | Real losses | Real fixed | Real added | Projected wins | Projected losses | Projected fixed | Projected added |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| ahead | 153 | 21 | 1,451 | 304 | 113 | 12 | 868 | 185 |
| axis | 124 | 10 | 583 | 115 | 105 | 15 | 136 | 24 |
| foot | 136 | 22 | 1,134 | 260 | 103 | 20 | 418 | 172 |
| cached | 144 | 20 | 1,014 | 266 | 107 | 16 | 426 | 192 |
| spread | 123 | 15 | 1,076 | 276 | 100 | 25 | 758 | 119 |

All four gave up much of the benefit. `axis` increased RGB error by 14
on `h1_r1`. `foot` increased RGB and adjacent error on `f_level_r1` by
104 and 312 respectively. `cached` changed three known subtitle pixels.
`spread` increased both RGB and adjacent error on `f_level_r1` and
`h1_r1`. Keep their measured controls in `short.json` to detect drift.
The original pacing and history rules stay in force.

## Clamp shortcuts

`whole` reuses the already sampled bilinear color at integer centers.
The existing 2×2 gather and clamp still follow that decision. This
replay checks whether skipping those three gathers also pays off.

* `still` checks for zero displacement and exact equality between the
  early bilinear color and the already available unfiltered center.
  The center participates in the clamping range. An equal value would
  be unchanged.
* `texel` checks for any exact integer center, fetches the clamped
  unfiltered texel with integer coordinates, and tests the same RGB
  equality. The texel is in the 2×2 footprint even at a clamped edge.
  Every mismatch follows the existing gather path.

The four arms in the timing packet are `whole`, `still`, `texel` and
`ahead`. The executable compares every pixel of `still` and `texel`
against `whole`. Only the color trial `ahead` can differ from that
control. The report requires all non-timing fields including candidate
CRCs, score extrema, phase metadata and the complete order to match
the earlier boundary replay.

Both exact shortcuts passed the 217 full-resolution software phases.
A separate replay exercised them on 66×80 and 97×67 edge charts.
All 1,152 phase comparisons per alternative matched under direct Auto,
Compat, packed and forced transfer routes. Each route included a
discarded recording before the last retry.

## Paired Android results

The second packet reproduced the earlier four-cell output checksums
and phase scores, including the altered boundary colors. Each alternative
ran 1,736 generated phases across both drivers and heights. Warm timing
counts each complete source pair once in each of the two middle passes.
For the four-pass measure, average the differences within each pair before
taking the median. That includes the first and discarded-recording retry
passes. The following medians are elapsed milliseconds above `whole`.

| Driver and size | Still warm | Texel warm | Ahead warm | Still all | Texel all | Ahead all |
|---|---:|---:|---:|---:|---:|---:|
| System 720 | +0.031 | +0.015 | +0.077 | +0.028 | +0.014 | +0.070 |
| System 1080 | +0.077 | +0.041 | +0.208 | +0.075 | +0.039 | +0.209 |
| Turnip 720 | +0.067 | +0.012 | +0.072 | +0.061 | +0.012 | +0.072 |
| Turnip 1080 | +0.179 | +0.024 | +0.205 | +0.178 | +0.028 | +0.205 |

`still`, `texel` and `ahead` won 4, 81 and 1 of 468 warm pairs
respectively. The four-pass counts were 1, 19 and 1 of 234. Both warm
orders, the first pass and the retry had slower overall medians on
every driver and size. Among scene medians, only `still` on the 1080p
cut was faster, by 0.005–0.006 ms. One factor median favored `texel`
by 0.004 ms at 3× on Turnip 1080p. See `tap-results.json` for all
scenes and factors.

The measured cost of `ahead` was lower than the previous incremental
cost of [the equivalent detail rule](README.md) on each cell. Those are
separate sessions with a common control, so the size of that improvement
needs a direct comparison. The remaining cost and the local quality
losses still argue against adoption. Keep these trials in the lab.

## Reproduction

Follow the [software environment and input preparation](README.md#rebuild).
Start in this folder and keep all builds and logs in private scratch.
Use the same host CPU slot allowance for every command. `out` holds
the seven full replay CSVs required by the score check. The same
`WORK/short` folder holds the repacked real and 1080p inputs.
The Android programs are rebuilt and verified offline.

```bash
set -eo pipefail
python3 -B short.py "$WORK/alternatives" --build "$WORK/joined" "$DD"
python3 -B short.py "$WORK/alternatives" --render "$TEXTURES" "$reflected" "$CAPTURE"
python3 -B short.py "$WORK/alternatives" --score "$out" | cmp - short.json
python3 -B tap_probe.py "$WORK/joined" "$DD" "$WORK/tap"
python3 -B tap_probe.py "$WORK/joined" "$DD" "$WORK/tap-edge" --edge
python3 -B tap_probe.py "$WORK/joined" "$DD" "$WORK/tap-arm" --ndk "$ANDROID_NDK_HOME"
(
    cd "$WORK/short"
    for h in 720 1080; do
        "$WORK/tap/replay/fg-$h" > "tap-host-$h.csv" 2> "tap-host-$h.err"
        for mode in GPU_DIRECT GPU_COMPAT GPU_PACKED GPU_TRANSFER; do
            base="tap-edge-$h-$mode"
            env "$mode=1" GPU_STRESS=1 "$WORK/tap-edge/replay/fg-$h" > "$base.csv" 2> "$base.err"
        done
    done
)
python3 -B tap_report.py "$WORK/short" --host | cmp - tap-software.json
# With the retained Android packet logs in TAP_RESULTS
python3 -B tap_report.py "$TAP_RESULTS" | cmp - tap-results.json
python3 -B -m unittest discover -s . -p 'test_*.py'
```
