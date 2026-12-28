# Choosing a ZeroSR route at arbitrary sizes · 26 December 2026

The quality tables here describe the first shared-knot display. On
quiet skies it amplified grain. On some surfaces with different
brightness at each camera offset it could draw a grid. The revised
[single-frame](../spatial/README.md) and
[four-phase](../temporal_bench/TRAINING.md) filters keep the same
spatial networks. See [grid, grain and detail](SURFACES.md) for the
first repair and [R3 placement](PLACEMENT.md) for the learned blend
and matched motion tests. [R6](EXTINCTION.md) keeps those filters and
revises the history used for reflections and lights that turn off.
The private gallery (local captures only)
preserves the earlier output for direct comparisons.

Start with **ZeroSR GPU at 0% extra sharpening**. It works on the current
frame, even when the render size changes. For a steady size and a budget
of one extra source frame, try **ZeroSR NPU at 0%**. It won the most
reconstruction tests. Count the corrections that arrived for their own
frame, especially at 120 Hz. These recommendations are for the development
code. The latest weights have laptop results. The physical tests below
used earlier weights. In [simulated misses](COVERAGE.md), alternating
corrected and uncorrected pictures caused more motion error than two
longer gaps with the same number of corrected pictures.

Leave jitter **off** for the single-frame profiles. For a game with
visible aliasing, a reliable projection and no existing strong AA,
try the four-phase mode with 20% display sharpening. It improves
stability in many moving scenes. Check a slow pan as well as a fast
turn. It can make prefiltered images and some fine foliage worse.
In a [second set of 24 cameras](SOURCES.md), jitter cut image error
about 9–10% on directly rendered inputs. On deliberately softened
inputs it increased both image and motion error.
See [phase recovery](PHASE.md) for repeated pictures, dropped
frames and static overlays.

On [resampled game footage](RECORDINGS.md), GPU and NPU lowered
single-frame image error by 1.39% and 3.44% against their respective
Lab 13 paths. Estimated motion error rose 0.86% on GPU and fell 1.22%
on NPU. Both lowered four-phase image error on all 96 settings.
Enabling jitter beat each route's own single frame on 42 settings.
In the [exact-ratio tests](RECORDINGS.md#exact-ratios-on-the-same-recordings),
the new GPU won single-frame image error at 1.5×. Lab 13 Full won at 2×.

On [original projection samples](CAMERA.md), earlier shifted pictures
also exposed single-frame differences, especially at 2×. Later camera
samples can favour a softer output even when the 1080p target clearly
favours the new reconstruction. Keep the model at full strength.
Zero extra sharpening leaves that correction intact.

## The change from Zero Lab 13

[Lab 13](ZERO13.md) uses specialized models at 1.5× and 2×. The
[first continuous GPU filter](../spatial/C9.md) removed that switch
but allowed adjacent patches to disagree at their common edge. The
[current models](../spatial/README.md) predict four corrections per
source pixel, shared with adjacent patches. They agree at an edge
and vary with each axis of scale. The GPU uses a sparse 6 × 6 input
and 44 first-layer channels. The integer network starts with a 5 × 5
kernel and sees a 9 × 9 neighborhood. Both feed the same output shader
and, with jitter, the same [history filter](../temporal_bench/TRAINING.md).

Use the [one-pixel and live resize tests](RESIZING.md) for continuity,
history recovery and when the NPU worker can start. A smooth response
to size and a faithful reconstruction are separate questions.
The [short-stay timing check](RESIZING.md#which-picture-reaches-the-output)
also tests which source the compositor actually displays. Waiting for
the replacement graph before buffering removed 230 repeats in this test.

## Image quality at 1080p

[Video scores](PERCEPTION.md) compare these same outputs with
VMAF, VMAF NEG and XPSNR, including C9 and FSR 1 at matched contrast.

The [laptop runs](evidence/temporal/continuous-26.json) use the real
Vulkan chain, with the integer reference supplying NPU corrections on
time. Use Grid Full as a common Lab 13 baseline. It runs the release
code at 20%. Single-frame continuous inference runs at 0%. All
four-phase results use 20% on the displayed image. No frame generation.

The core set crosses a forest walk, town turn and mixed strafe with
eight sizes from 640 × 360 to 1918 × 1078, including 1365 × 767. Each
24-frame run scores frames 14–23, after checking the predecessor.
For each case, compute the percentage change in luma RMS against a
64-sample reference and the percentage change in motion error. The
latter follows reference surfaces and measures the change of error
after a separable 1–2–1 blur (`flick2`). Lower is better. Detail is the
change in aligned high-frequency contrast, in percentage points.
Averages weight every case equally. Contrast can rise with shimmer.

| Input | Route vs Full | Image error | Motion error | Detail | Lower image / motion out of 24 |
|---|---|---:|---:|---:|---:|
| Single frame | GPU | −4.49% | −5.09% | +2.93 | 24 / 24 |
| Single frame | NPU estimate | −7.50% | −8.80% | +2.99 | 24 / 24 |
| Four phases | GPU | −5.23% | −9.37% | +4.20 | 23 / 24 |
| Four phases | NPU estimate | −7.51% | −12.44% | +4.06 | 24 / 24 |
| Single frame, 2 × 2 AA | GPU | −5.40% | −1.51% | +6.07 | 24 / 17 |
| Single frame, 2 × 2 AA | NPU estimate | −7.51% | −3.68% | +7.91 | 24 / 23 |
| Four phases, 2 × 2 AA | GPU | −6.53% | −6.72% | +7.11 | 23 / 22 |
| Four phases, 2 × 2 AA | NPU estimate | −8.08% | −7.97% | +8.71 | 23 / 22 |

Against Grid Lite, the GPU lowered single-frame image / motion error
5.21% / 5.72% and four-phase error 5.86% / 9.98%. The gains against
Full were smaller at its two specialized sizes.

| Core sizes | Cases | GPU single frame | GPU four phases | NPU estimate single frame | NPU estimate four phases |
|---|---:|---:|---:|---:|---:|
| 960 × 540 | 3 | −3.64% | −3.02% | −6.31% | −5.24% |
| 1280 × 720 | 3 | −3.26% | −3.66% | −6.41% | −6.28% |
| Other six sizes | 18 | −4.84% | −5.86% | −7.89% | −8.09% |

These are image errors. At 720p the jittered GPU lost to Full by 0.69%
on the forest walk. It gained 4.31 points of contrast. On a separate
slow forest pan (1278 × 718, seed 19688), GPU motion error increased
11.97% and the NPU estimate increased 4.60%. Look at those scenes before
increasing strength. On the eight rest, stop and cut tests (`pause`), the
jittered GPU reduced image error on all eight but lost on motion in two.

### How much came from the spatial network?

Feed the Grid Full correction through the current reconstruction too
(`isolated_full`). This controls for the common base and history filter.
It compares the correction each model can deliver, including packing
and interpolation. Four-phase inputs then accumulate those differences.

| Input | Route | Image error | Motion error | Detail |
|---|---|---:|---:|---:|
| Single frame | GPU | −3.67% | −4.92% | +2.33 |
| Single frame | NPU estimate | −6.71% | −8.64% | +2.39 |
| Four phases | GPU | −3.29% | −4.19% | +3.78 |
| Four phases | NPU estimate | −5.62% | −7.43% | +3.64 |

The newer GPU lowered single-frame image error on 23/24 and motion
error on 22/24 in this control. The integer model lowered both measures
on 24/24, with or without jitter. Both the correction and what the
compositor does with it contribute to the full result.

### What changed just by enabling jitter?

Compare each route to itself at the same size. On single-sample input,
the GPU reduced image / motion error by 2.02% / 5.66% and the NPU
estimate by 1.27% / 5.13%. Motion improved on all 24 in both cases,
at a cost of 1.05 and 1.25 points of contrast. Full improved by
1.20% / 0.99%, with 14 motion wins and a 2.32-point contrast loss.

With 2 × 2 coverage, enabling jitter raised image / motion error by
1.68% / 2.87% on GPU and 2.28% / 3.80% on the integer model. The
corresponding penalties for Full were 2.96% / 9.03%. These are the
effects of the complete modes, including their display controls.

### Matching contrast to the original continuous model and FSR 1

At the [profile settings](../spatial/README.md#choosing-sharpening),
the GPU lowered single-sample image / motion error by 7.11% / 11.32%
against C9 at 20%, with 6.09 points less contrast. Against FSR 1 at
20% it lowered error by 8.60% / 9.79%, with 1.56 points less contrast.
For a second comparison, interpolate the [measured slider curves](evidence/spatial/slider-26.json)
between adjacent levels to match each baseline's aligned contrast.
Keep only a unique crossing within the measured range.

| Baseline | GPU matched cases | GPU image / motion | NPU estimate matched cases | NPU estimate image / motion |
|---|---:|---:|---:|---:|
| C9 at 20% | 20/24 | −3.95% / −8.13% | 19/24 | −7.33% / −11.98% |
| FSR 1 at 20% | 14/24 | −4.48% / −7.88% | 14/24 | −6.92% / −11.36% |

Every retained pair improved on both measures. A per-scene match is
a diagnostic. There is no per-scene slider adjustment in the profiles.

## Comparison to the released NPU worker

The [complete comparison](WORKERS.md) pairs both routes with their
predecessors on all 248 laptop renders. It separately compares the
networks using the same filter and checks the old worker against 70
archived hardware captures. For 1.5× and 2× on game imagery, see
[the 1080p specialist window tests](PANEL.md).

[Lab 13 device runs](evidence/temporal/lab13-device.json) include real
HTP output. The `stress` group pairs 24 of these scenes and sizes with
the laptop `challenge` group by exact input, labels, reference, motion,
surface IDs and scored frame range. Each stream is 48 frames. The
new GPU uses laptop Vulkan. The new NPU uses the integer reference.

| Input | Route compared to its Lab 13 counterpart | Image error | Motion error | Detail | Lower image / motion |
|---|---|---:|---:|---:|---:|
| Single frame | GPU vs Full | −4.33% | −5.46% | +2.24 | 24 / 24 |
| Single frame | NPU estimate vs HTP | −8.14% | −10.56% | +1.70 | 24 / 24 |
| Four phases | GPU vs Full | −6.60% | −8.62% | +4.93 | 24 / 23 |
| Four phases | NPU estimate vs HTP | −9.11% | −13.00% | +4.08 | 24 / 24 |

## What ran on the Thor

An [earlier pilot](evidence/temporal/pilot-26.json) ran both sides
offscreen on Adreno 740 and Hexagon v73. It used a 48-channel GPU
and the 5 × 5 NPU weights from `ee22a7af`, before the current six-term
scale response and later history changes. Three cases pair the forest
walk at 540p, town turn at 720p and mixed strafe at 1365 × 767.

| Input | Route | Image error | Motion error | Detail |
|---|---|---:|---:|---:|
| Single frame | GPU vs Full | −4.16% | −3.82% | +1.04 |
| Single frame | HTP vs HTP | −7.98% | −8.71% | +1.24 |
| Four phases | GPU vs Full | −4.84% | −8.76% | +2.55 |
| Four phases | HTP vs HTP | −8.32% | −13.55% | +2.18 |

At 1280 × 720 and a 60 Hz replay cadence, median GPU time was 1.63 ms
single-frame and 3.18 ms with jitter. The NPU route used 0.75 / 2.28 ms
on the GPU and 2.15 / 2.28 ms on HTP. These stages overlap. At 60 Hz
all eight paced NPU tests supplied 120 of 120 responses. At 120 Hz
the 720p tests supplied 480 and 479 of 480, and the near-native tests
477 and 480 of 480. These intervals exclude game rendering, scanout and
frame generation. A buffered source still costs one frame.

The [same pilot on the laptop](evidence/temporal/pilot-agreement.json)
covers all eight sizes in both modes. Across 16 comparisons per route,
the largest differences relative to the Thor were 0.14% image and
0.10% motion on GPU, and 0.12% and 0.15% on NPU. Individual pixels can
differ substantially. On the worst sequence the 99.9th percentile of
absolute RGB-channel differences was 17 levels and the maximum 92.
This supports comparing aggregate scores. The later models still need
their own device test for quality, cost and coverage.

## Recompute the tables

From the ZeroSR directory, using Python 3. The first command prints
each individual change, including losses. Use `--groups challenge moved
pause neighbors` for the other camera sets.

```sh
e=measurements/evidence/temporal
python3 spatial/paired.py "$e/continuous-26.json" --host --groups core --each
python3 spatial/paired.py "$e/continuous-26.json" --host --groups core --against isolated_full
python3 spatial/paired.py "$e/continuous-26.json" --host --groups core --against single --routes gpu npu full
python3 spatial/paired.py "$e/continuous-26.json" --host --device-baseline "$e/lab13-device.json"
python3 spatial/paired.py "$e/pilot-26.json"
```

Raw channel differences, costs and missed responses stay in the pilot
records. The [replay guide](../temporal_bench/README.md) explains how
to build the chains, check phase and score the same frames.
