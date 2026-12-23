# Fixed HUD edges during camera turns

This concerns the four-phase resolve (`tsr=0`). The accumulator, the default since 2026-12-21,
has no camera gate; see [the temporal bench](../../temporal_bench/README.md).

At a camera score of 0.995 or higher the resolve uses the current color frame.
At that point Standard decides whether to undo jitter once per 2×2 input cell.
A single moving background texel can shift a fixed letter by the current phase.
Temporal Detail can reduce that offset for the whole cell. The residual follows
the same sampling position. The motion map and camera decision stay unchanged.

Cells already classified as fixed keep their original position. To reduce
the offset on a remaining cell, Detail requires all three conditions.

* Same-phase change `r` and phase response `g` both stay below 0.07.
* Cell contrast `b` exceeds `2g + r` by more than 0.10.
* At least one of the four axial neighbors has contrast below 0.17.

Change above 0.034 or minimum neighbor contrast above 0.07 gradually weakens
the effect. The contrast ramp reaches full strength at a margin of 0.23.
The neighbor check suppresses a false match on moving stripes that
repeat each four-frame cycle. The guard cannot identify every overlay or
distinguish every repeating texture. It remains part of opt-in Detail.

## Reproduction

Use the [desktop replay](README.md#reproduction) to build Standard and
Detail. The following test needs no captures.

```powershell
& $python -B "$x/turn.py" "$r/replay.exe" "$r/standard" "$r/detail"
```

`turn.py` renders screen-space strokes over a panning background and compares
the result with the same input at zero offset. Each scale covers four formats,
fixed and changing strokes, and an optional synthetic residual. Every case
must reduce mean absolute error (MAE), the RMS change in signed error over
time, and the jump when crossing the camera threshold. The latter holds
color and phase constant and changes only the camera ramp. The clean background,
a moving diagonal pattern and a changing high-contrast edge must still match
Standard byte for byte.

| RTX 5080 | MAE before → after | Change RMS | Camera threshold RMS |
| --- | ---: | ---: | ---: |
| 192×108 → 288×162 | 9.52 → 7.79 | 32.57 → 27.57 | 12.98 → 10.93 |
| 144×81 → 288×162 | 9.37 → 7.74 | 32.15 → 27.43 | 12.70 → 10.93 |

The 32 cases also passed on Radeon integrated graphics and llvmpipe with
synchronization validation. A version without the neighbor check failed the
diagonal pattern on RTX 5080.

## Offscreen results on Thor

The Adreno 740 replay used DD Turnip 1.7.0 (`d3833b65ac`) at 1920×1080.
The reference was Detail with the
[stationary stroke guard](README.md#guard-comparison-on-thor).
Each 20-frame pan used two matching views cropped from a chronological OpenMW
4K sequence. One view received seven fixed and seven changing overlays derived
from paired native captures. Colors and opacity were approximated. The test
compares the difference between the two views with the native 1080p
difference at 1,632 positions per label, including its two-pixel border. Scores
cover the 13 fully locked outputs, in RGB levels out of 255.

| Fixed lettering | MAE before → after | Change RMS before → after |
| --- | ---: | ---: |
| 540p Grid Lite | 15.23 → 14.41 | 21.77 → 17.68 |
| 540p without Grid | 15.94 → 15.31 | 20.23 → 16.67 |
| 720p Grid Lite | 10.04 → 8.72 | 22.64 → 17.39 |
| 720p without Grid | 9.88 → 8.78 | 21.23 → 16.43 |

Of the 28 fixed label comparisons, 24 improved both measures and four tied.
On changing labels the average MAE improved by less than 0.015 in each run.
The clean view samples, seven startup frames and a separate full-frame
moving rail pattern matched. These checks cannot establish live motion quality
or the effect of real phase delivery.

GPU timestamps for motion, camera and resolve used a separate input with a
synthetic ramp residual. F1 source frames had no injected phase and serve only
as GPU load. Median time rose from 601.25 to 638.07 µs at 720p and from
508.96 to 547.50 µs at 540p. The median paired increases were 6.10% and
7.52%. Stationary, spatial and camera-disabled outputs matched exactly.
These figures exclude Grid, generation and presentation.

## Desktop comparison with earlier Detail

The [phase study](README.md#temporal-detail) uses a
historical audit requiring identical output during all turns. For the new
camera behavior, compare the two Detail builds directly. The 41-case RTX 5080
run had identical admission traces and 37 identical output hashes. The four
changed sequences were `pan-hud` and `fixture` at both scales. In `pan-hud`
the stripe neighborhood jump RMS fell from 71.42 to 9.31 at 540p and from
63.50 to 5.83 at 720p. In `fixture` the scenery scores and stationary lettering
were unchanged. At 720p the moving compass improved by 0.19 MAE, while
translucent lettering at 720p and the counter at 540p worsened by about 0.001.

On a separate chronological OpenMW trajectory all 17 locked 720p frames
matched and two of 17 at 540p changed. The largest increase in any measured
region’s RMS error was 0.003 on the 540p HUD.

The tested Detail module has SHA-256
`21714efc5df7dbfc88ffa2447717254f82072655064963b4782cbcb4f6ed04e4`.
The replay-only direct-cell Detail variant matched the image path on RTX
and Radeon. Hardware timing above uses the image path. Standard and both
unlocked spatial shaders retained their previous bytes.
