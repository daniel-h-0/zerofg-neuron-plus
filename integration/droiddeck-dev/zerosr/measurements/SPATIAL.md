# ZeroSR across render sizes · 25 December 2026

The [26 December profiles](CONTINUOUS.md) start at 0% on both processors.
This page records the earlier [GPU profile](../app/README.md#development-profiles) at 10%.
It follows changing input sizes without waiting for a worker. At a steady
size, **ZeroSR NPU at 0%** produced the best reconstruction of the two
in the measured motion sequences. It trades a buffered source frame for
finer detail and lower GPU time. Both settings apply the full correction.

These results cover the workspace models and matched DroidDeck code,
before release. The [design](../spatial/README.md) explains the difference
from the earlier [nine-coefficient GPU model](../spatial/C9.md), called C9
here. Grid Lite, the original NPU route and C9 are three different baselines.
See the [Lab 13 comparison](ZERO13.md) for the release models with and without jitter.
The [follow-up](LEARNED.md) changes temporal reconstruction and when the
NPU can start. The single-frame profiles in that test use the same weights as here.

![Image and motion error saved over the plain scaler and GPU cost for a fixed output](../figures/spatial.svg)

The horizontal axis follows the render height at a fixed 1920 × 1080
output. Higher is better in the first two panels. Lower is better in the
last. Dots are measured sizes. Each of the 46 heights uses the tested
width nearest 16:9 within two pixels, with both axes enlarged. Single-axis
tests appear in the tables. The cost panel starts at 480p. [Regenerate the
figure](../spatial/chart.py) from the data below.

## What actually ran on the Thor

- Adreno 740, Hexagon v73, DD-Turnip 1.9.0. A shell replay recorded
  DroidDeck's Vulkan effects chain into offscreen images. The NPU route
  launched its private QNN worker and used actual HTP replies. No game,
  swapchain presentation, display timing or generated frames were involved.
- [Six moving sequences](evidence/spatial/thor-quality.json) paired
  960 × 540 with a forest walk, 1280 × 720 with a town turn and 1365 × 767
  with a sideways camera move. Each used one sample and 2 × 2 coverage.
  The 540p and 720p inputs exercise both legacy fixed-ratio models.
  The odd input uses legacy Grid features. The six sequences test the
  hardware path. They cannot isolate a size effect from a change of scene.
- For each arm the replay supplied frames 12–23 of a 24-frame stream,
  plus a drain. Scoring used the same source indices 14–23 and frame 13
  for motion. For both NPU methods the reply and the buffered source
  had to agree at all 11 positions. The twelve GPU and NPU readbacks
  were also repeated after the shader and resize changes. All 13 frames
  of each matched byte for byte.

The table shows changes from each baseline. Negative error is better.
The last column is the change in high-frequency contrast in percentage
points. Extra contrast can also amplify errors.

| New profile | Compared with | Image error | Motion error | Contrast |
|---|---|---:|---:|---:|
| GPU | C9 at 20% | −5.55% | −9.94% | −8.79 |
| NPU | C9 at 20% | −8.35% | −12.77% | −7.59 |
| GPU | FSR 1 at 20% | −7.78% | −7.14% | −1.02 |
| NPU | FSR 1 at 20% | −10.49% | −10.05% | +0.18 |
| GPU | FSR 1 at 75% | −21.02% | −18.17% | −16.90 |
| NPU | FSR 1 at 75% | −23.30% | −20.75% | −15.70 |
| GPU | Legacy NPU at 20% | −3.31% | −1.49% | +1.17 |
| NPU | Legacy NPU at 20% | −6.20% | −4.55% | +2.36 |
| NPU | New GPU | −3.00% | −3.13% | +1.20 |

Both profiles reduced both errors vs. C9 and FSR 1 at 20% in all six
cases. The NPU beat the GPU and legacy NPU in all six. The GPU beat
legacy NPU on image error in five and motion error in four. The more
strongly sharpened FSR 1 setting is included to show the existing menu
choice. A lower error alone cannot tell you which picture you prefer.

[Four archived Gloomwood inputs](evidence/spatial/thor-game.json) went
through nine filters each. The input sizes were 1152 × 648, 1440 × 810,
1488 × 836 and 1632 × 918. The third produced 1920 × 1079. The others
produced 1920 × 1080. Each filter replayed the same still for 20 inputs.
The saved NPU pictures required matched replies for the last two sources.
The output hashes identify the readbacks. RMS against the host in this
file checks the implementation. There is no registered native target for
these stills, so they are excluded from the quality scores.

**Unusual shapes.** [Sixteen patterned inputs](evidence/spatial/thor-geometry.json)
also exercised changes on one axis, 4:3, 16:10, portrait, a 64 × 64
input, more than 4× enlargement and odd outputs. They included
1919 × 1080 and 1920 × 1079 to 1920 × 1080. For each input, at least
99% of the RGB channel values were within one level of the matching
host replay on GPU and two on NPU. The maximum differences were three
and seven respectively. A flat colour patch remained exact on both.
The NPU used imported replies for both final samples in all 16 tests.
[Reproduce the check](../temporal_bench/README.md#odd-sizes-and-single-axis-enlargement).

## Costs at a fixed output

Median microseconds per input, offscreen. Columns for different
processors **overlap**. HTP execution alone excludes luma preparation,
copies, synchronization, reconstruction and source buffering.

| Render | GPU 10% | FSR 1 20% | GPU work on NPU route | HTP execute | HTP p95 |
|---|---:|---:|---:|---:|---:|
| 853 × 480 | 756 | 1018.5 | 614 | 946 | 1057 |
| 960 × 540 | 820 | 1018 | 640.5 | 1191 | 1324 |
| 1152 × 648 | 953 | 1021 | 703 | 1721 | 1827 |
| 1280 × 720 | 1059 | 1022 | 750 | 1927 | 1999 |
| 1365 × 767 | 1133 | 1024 | 789 | 2227 | 2386 |
| 1440 × 810 | 1196 | 1024 | 820 | 2525 | 2663 |
| 1536 × 864 | 1287 | 1025 | 873 | 2952 | 3120 |
| 1728 × 972 | 1499 | 1027 | 959 | 3487 | 3806 |
| 1918 × 1078 | 1730 | 1027 | 1089 | 4521 | 4722 |

[GPU timestamps](evidence/spatial/thor-timing.json) use 615 MHz as
observed on the Thor. Three runs per size and method, 20 frames per run,
discard the first eight. The command buffer ran 13 times for each input,
measuring the final submission. [A second pass](evidence/spatial/thor-gpu.json)
compared the regular filter with `grid=any`. The two medians agreed within
1 µs at all nine sizes. With FSR 1 sharpening disabled, the RCAS pass
disappeared and its median fell to 752–762 µs.

The HTP probe cycled four inputs for 48 graph executions, omitted eight
warmups and reported the lower median and 95th percentile of the other
40. The private process voted for performance as in the worker. Repeated
outputs matched exactly. An [independent six-size check](evidence/spatial/thor-execute.json)
compared the corrected output to the integer reference. At least 99% of
RGB channel values were within two byte levels at each size. The maximum
difference was four. This is why real-device scores are reported separately.

## Startup, misses and changing resolution

In the [nine-size pass](evidence/spatial/thor-pace.json) at 60 fps, each
new graph started cold. Across 1440 inputs, 248 frames in total
preceded their first correction. Every remaining frame received the
correction for its own buffered source (1192/1192). First correction
took 389–577 ms. At 120 fps we repeated four sizes with cached graphs,
480 submissions each.

| Render at 120 fps | Corrected from first hit | Coverage | First correction |
|---|---:|---:|---:|
| 1280 × 720 | 458 / 458 | 100% | 197 ms |
| 1440 × 810 | 456 / 457 | 99.78% | 205 ms |
| 1728 × 972 | 450 / 458 | 98.25% | 199 ms |
| 1918 × 1078 | 425 / 457 | 93.00% | 208 ms |

At high refresh close to native, even a steady input missed corrections
with no game competing for time. Prefer GPU there, or render natively
if the small reduction in source pixels buys little.

The [cache run](evidence/spatial/thor-npu.json) covered 18 independent
starts, including a change of sharpening. The five new graph keys took
213–283 ms to prepare. All 13 repeated keys loaded in 10–15 ms. Those
times exclude process and backend startup. At 720p60, first correction
arrived around 456 ms from a cold start and 205 ms with a cached graph.
Counting from first correction, all 306 eligible replies arrived at
30 fps, all 1701 at 60 and 551 of 552 at 120. These rates use the actual
input cadence of a paced replay, without game rendering.

[Two resize sequences](evidence/spatial/thor-resize.json) at 60 and
120 fps held A for two seconds, changed size every frame for 0.8 s,
held B for two seconds, changed again for 0.8 s and returned to A.
One sequence stayed within a pixel of 720p, the other ran between
540p and 767p. The final NPU path launched exactly three workers per
run. There were no stale replies or worker launches during the bursts.
The first corrections after settling took 587–621 ms with new sizes,
314–335 ms on reuse. Persistent size changes therefore favor GPU.

| CPU time recording one frame during the bursts | At 60 fps | At 120 fps |
|---|---:|---:|
| GPU display filter | 179–192 µs | 134–143 µs |
| NPU before skipping history allocation | 5354–7382 µs | 2878–3365 µs |
| NPU with direct base during changes | 161–176 µs | 133–138 µs |

Ranges span the medians of four bursts. The first transition has separate
costs up to 2.60 ms on the new NPU route. The [GPU allocation test](evidence/spatial/thor-allocation.json)
also compared equal pictures with and without reusing the feature image.
Resizing by a pixel went from about 756 to 164 µs of CPU recording time.
These are CPU costs, separate from GPU timestamps.

In the [earlier buffer test](evidence/spatial/thor-import.json), importing
the NPU output buffer instead of copying through host memory raised
coverage at 1918 × 1078 and 120 fps from 38–40% to 95–97% after warmup.
Five pairs of output captures agreed. This was a path comparison with
the same executable and different import settings. Hardware or runtimes
that require a copy can have lower coverage.

## What changes with render size

The [eight main sizes and sharpening sweeps](evidence/spatial/curves.json)
use the same three camera paths at **every** size. Each scene is rendered
at 640 × 360, 853 × 480, 960 × 540, 1152 × 648, 1280 × 720, 1365 × 767,
1440 × 810 and 1918 × 1078. Each is drawn directly, then separately
with 2 × 2 coverage. The high-resolution reference uses 64 samples per
pixel. These are generated scenes with camera motion, thin geometry,
foliage, occlusions and a HUD. The camera paths and texture seeds differ
from training and [slider calibration](evidence/spatial/calibration.json).

The GPU images are Vulkan replays. The NPU column uses the quantized
C++ reference with replies injected for the correct source at one frame
of delay. This isolates what the model can produce at full coverage.
The real-device check above covers the effect of hardware differences.
An entry below is the arithmetic mean of the percentage changes in RMS
for 48 equally weighted cases. The percentages describe error against a
reference. They do not measure perceived quality.

| Reference | GPU image | GPU motion | NPU image | NPU motion |
|---|---:|---:|---:|---:|
| C9 at 20% | −4.85% | −9.56% | −7.58% | −12.33% |
| Grid Lite | −4.31% | −1.72% | −7.04% | −4.71% |
| [Grid Full](#grid-full-at-the-exact-ratios) | −3.34% | −0.82% | −6.10% | −3.83% |
| FSR 1 at 20% | −7.80% | −6.81% | −10.41% | −9.66% |
| Plain five-tap scaler | −6.44% | −2.16% | −9.10% | −5.14% |
| Same base with correction disabled | −6.29% | −1.62% | −8.95% | −4.61% |

GPU reduced image error vs. C9 in 46/48 cases. The two losses were at
antialiased 540p, by 0.43% in town and 0.17% in the mixed scene. NPU
reduced it in 48/48. Both reduced motion error vs. C9 in all 48. The
plain filter sometimes moved less than the new models. GPU beat its
motion score in 39 cases and NPU in 44.

**At comparable contrast.** C9 at 20% has more high-frequency contrast
than either default. Interpolating each new model's slider to C9's
contrast still lowered both errors everywhere a unique match existed.
The slider value varies from case to case. Missing or ambiguous crossings are excluded.

| Matched to C9 at 20% | Cases | Image | Motion |
|---|---:|---:|---:|
| GPU, direct | 17/24 | −1.06% | −2.57% |
| GPU, 2 × 2 | 21/24 | −1.88% | −4.13% |
| NPU, direct | 17/24 | −5.32% | −7.66% |
| NPU, 2 × 2 | 20/24 | −5.52% | −8.87% |

**Beyond the eight sizes.** The [additional 52 shapes](evidence/spatial/sweep.json)
bring the total to 60. Every shape uses all three scenes, each with and
without 2 × 2 coverage. The table shows mean changes from C9 at 20%.
The smaller groups are subsets of the first row.

| Input dimensions | Cases | GPU image | GPU motion | NPU image | NPU motion |
|---|---:|---:|---:|---:|---:|
| All 60 | 360 | −5.08% | −9.30% | −7.80% | −11.98% |
| 320 × 180 and 479 × 270, beyond the 4× training range on at least one axis | 12 | −1.57% | −14.14% | −2.65% | −17.19% |
| 959–961 × 540 | 18 | −2.45% | −11.11% | −5.25% | −14.31% |
| 1279–1281 × 720 | 18 | −6.04% | −9.62% | −8.88% | −12.24% |
| 960 × 720 and 1024 × 768 | 12 | −4.43% | −9.63% | −7.06% | −12.20% |
| 1280 × 800 | 6 | −6.70% | −8.67% | −9.24% | −11.11% |
| Only one axis enlarged | 24 | −6.55% | −5.86% | −9.34% | −7.71% |

For image error, GPU beat C9 in **350/360** and NPU in **360/360**.
All ten GPU losses were antialiased inputs at 540p or below, seven in
town and three in the mixed scene. The largest was 1.92% at 480 × 270.
Both defaults beat C9 on motion in every case. Against FSR 1 at 20%,
both reduced both errors in every case, with mean changes of −7.83%
and −7.01% on GPU, −10.45% and −9.76% on NPU.

There is less to gain on already smooth content. Against the plain
five-tap scaler, GPU reduced image error by 6.12% on average and motion
error by 2.08%. NPU reduced them by 8.80% and 4.96%. Both improved image
error in every case. Motion improved in **292/360** for GPU and **331/360**
for NPU. At 1919 × 1080 the GPU correction added 0.05% and 0.08% image
error over its own uncorrected base in the two single-sample forest and
town scenes. At that point, prefer native rendering.

An [independent replay](evidence/spatial/repeat.json) with the final
source-index reporting reproduced all nine fixed settings in the main
48 cases. The comparison checks the recorded scores, including contrast.

**One pixel at a time.** [Five-step sweeps](evidence/spatial/neighbors.json)
vary width or height alone through each special size. Compare the sum
of the two changes touching the exact size with the sum of the two outer
changes, in RMS luma. Across 24 short sweeps, Grid Lite reached a ratio
of 1.099, C9 0.999, the new GPU 0.996 and the new NPU 0.997. C9 had
already addressed switching. The remaining issue was the boundary
*within* the reconstructed picture.

**Where two source cells meet.** At a fixed output pixel, move a
high-contrast edge or wire across the cell boundary by a tiny fraction
of a source pixel. On the [Thor phase charts](evidence/spatial/thor-edges.json)
the largest spread fell from **47 byte levels to 2** on either route,
including a separate check at 100% sharpening. This is a stress test
of continuity, independent of gameplay motion. The final binaries
reproduced all 74 earlier phase and line readbacks byte for byte.

**Overshoot.** [Lines, stairs and lettering](evidence/spatial/edges.json)
use gray levels 45 and 210. Over 11 sizes, two coverage settings and four
bands, peak excursion went from 45 levels with C9 to 5 with either new
model. FSR 1 measured 6 at 20% and 29 at 75%. Average band RMS was 18.16
for C9, 17.82 for GPU and 17.44 for NPU. An overshoot limit alone would
favor the plain scaler, which never overshot but had 20.14 RMS.

### Grid Full at the exact ratios

The [Grid Full replay](evidence/spatial/full.json) repeats the eight
main sizes and adds four neighboring widths. All common control scores
matched the earlier runs. The table gives **absolute luma RMS error**
at a fixed 1920 × 1080 output, averaged over three scenes and two sampling
modes. Lower is better. Only the middle width in each group hits the
specialized Grid model.

| Render width | Height | Grid Full | C9 | GPU 10% | NPU 0% |
|---:|---:|---:|---:|---:|---:|
| 959 | 540 | 7.585 | 7.587 | 7.344 | 7.155 |
| **960** | 540 | **7.444** | 7.537 | 7.327 | 7.146 |
| 961 | 540 | 7.581 | 7.576 | 7.340 | 7.153 |
| 1279 | 720 | 6.026 | 6.145 | 5.789 | 5.627 |
| **1280** | 720 | **5.861** | 6.120 | 5.767 | 5.609 |
| 1281 | 720 | 5.993 | 6.113 | 5.758 | 5.597 |

At 720p the difference between the neighbors' mean and the middle
value fell from 0.149 for Grid Full to 0.007 for GPU and 0.003 for NPU.
At 540p the same differences were 0.139, 0.015 and 0.008. Variations in
the samples themselves remain even with continuous scaling.

Keep Grid Full available for motion-sensitive games. At exactly 1.5×
and 2× the GPU preset reduced image error in 11/12 cases but motion
error in only 4/12. Turning GPU sharpening down to 0% brought the
motion count to 7/12. NPU won 12/12 and 9/12 respectively. The largest
GPU regression was antialiased 540p in the forest, with 0.36% more
image error and 3.88% more motion error.

Across all 48 main cases, the counts against Grid Full were 47/48 for
GPU image error and 30/48 for motion. NPU won 48/48 and 42/48.
The four neighboring widths added 24 cases. Both reduced image error
in all 24. GPU reduced motion error in 16 and NPU in 20. With the
accumulator locked in a separate 24 cases, GPU reduced image error in
20 and motion error in 19. NPU reduced both in all 24.

## Why these defaults

- **GPU at 10%.** Compared with 0%, it restored about one more point
  of contrast. At 20%, direct inputs had more image and motion error
  and the extra reduction in antialiased image error was small. Try 0%
  if motion matters most.
- **NPU at 0%.** Even at zero, it restored 10.23 points of contrast
  over the plain scaler on 2 × 2 coverage. Raising it to 40% changed
  motion error vs. plain from −3.16% to +1.01% on those inputs.
- **Already blurred images are different.** We reduced 21 archived
  game pictures to two sizes each by [area integration](evidence/spatial/area.json)
  and [single bilinear sampling](evidence/spatial/point.json) and reconstructed
  their original 1280 × 720 images. With area reduction C9 beat both
  defaults. NPU at 40% beat C9 at both sizes and improved over NPU at
  0% on all four tests. These pictures are stills. They cannot test
  shimmer, and reducing an existing image adds blur that a lower game
  render size need not have. This is a manual adjustment for soft sources.
- **Jitter on.** [24 independent accumulator comparisons](evidence/spatial/accumulator.json)
  with the same 20% post-sharpen and confirmed lock reduced image and
  motion error vs. C9 in every case. Mean changes were −1.41% and −3.29%
  on GPU, −3.74% and −5.55% on NPU. The upscaling-only presets leave
  jitter off.

### Archived game sequences

**Keep the defaults for directly rendered games. Try NPU at 40% if the
game has already softened the image.** On the [archive test](evidence/spatial/changes.json),
40% restored detail lost in the reduction. It also made fine features
vary more as they moved.

We used all 86 saved 1280 × 720 frames from eight sequences, including
the 21 stills above. Four reductions used area integration, at 640 × 360,
853 × 480, 1024 × 576 and 1152 × 648. Two used single bilinear samples,
at 769 × 433 and 853 × 480. Each clip and reduction has equal weight
in the 48 comparisons. The host replay used the same GPU path and
quantized reference as the generated scenes.

| Setting | Compared with | Image error | Change error | Tracked pan error |
|---|---|---:|---:|---:|
| GPU 10% | C9 20% | +2.93% | +5.23% | −16.72% |
| NPU 0% | C9 20% | +1.79% | +4.71% | −17.72% |
| GPU 10% | FSR 1 20% | −1.20% | −0.77% | −11.08% |
| NPU 0% | FSR 1 20% | −2.31% | −1.42% | −12.12% |
| GPU 40% | GPU 10% | −1.76% | −3.51% | +7.15% |
| NPU 40% | NPU 0% | −2.85% | −6.10% | +9.39% |
| NPU 40% | C9 20% | −1.15% | −2.21% | −10.00% |

The first two columns of results use the original capture order.
**Change error** measures how accurately the reconstruction follows
changes at the same screen pixels. Only 46 of 78 pairs are consecutive
game frames. The others have index gaps of two to four. Source jitter,
motion and occlusion can all affect this number.

**Tracked pan error** isolates sensitivity to sampling position.
Move the middle frame of each clip one output pixel right and one down
at each of six steps, before reduction. Follow the same interior pixels
and measure the change in blurred reconstruction error. This controlled
pan has known motion and no disocclusions. [The procedure](../temporal_bench/README.md#changes-between-captures-and-a-known-camera-move)
keeps it separate from the recorded sequence.

At 40% the NPU reduced image error against 0% in **48/48** comparisons
and raised tracked pan error in **48/48**. Against C9 at 20%, NPU at 40%
reduced both errors in all 48. C9 beat the two defaults on image error
for most of these already filtered pictures. Its tracked pan error was
higher in every case. Judge the adjustment in motion as well as at rest.

## Reading and repeating the measurements

[Build and replay instructions](../temporal_bench/README.md#qualifying-spatial-defaults)
cover the reference implementation, masks, sharpness sampling, source
alignment, timing and resize tests. Use the old compositor at
`081230f5` for C9 and the earlier NPU route. Use the stored scene
names and seeds in each file. The input height alone is insufficient
for odd and asymmetric sizes. The records include exact dimensions,
executable hashes, and input or output hashes where applicable.

The generated-scene scorer compares luma against the reference. Motion is the change in
blurred reconstruction error after compensating for movement and excluding
object-ID mismatches. Contrast is the projection of the high-frequency
output onto reference detail. The signed changes in the tables are
computed by [comparison.py](../spatial/comparison.py). A smaller projection
can mean less false contrast or lost detail. Inspect edges, textures and
moving content as well as the scores.

The experiments establish offscreen behavior on this device, and model
behavior on the supplied scenes. They leave game contention, frame
pacing at scanout, input-to-display latency, power and other chipsets
unmeasured. No game settings, installed runtime or public release changed.
