# Detail and motion at 1080p · 26 December 2026

**The gains over Lab 13 show up in the video scores too.** On
single-sample input the original continuous model, C9, can still
look crisper. Even at matched contrast C9 scores higher on both
VMAF models. The newer filters have less motion error and higher
luma XPSNR. The choice depends on what catches your eye during a pan.

## Against Zero Lab 13 Grid Full

Mean changes on the 24 [core comparisons](CONTINUOUS.md). Higher
is better for the two VMAF scores and XPSNR. Lower is better for
the change in error along the true motion. Each row compares the
same input on both sides. All NPU results use the on-time
integer reference on the laptop.

| Input | Route | VMAF | VMAF NEG | XPSNR Y (dB) | Motion error | Higher VMAF / NEG / Y out of 24 |
|---|---|---:|---:|---:|---:|---:|
| Single frame | GPU | +1.48 | +1.40 | +0.43 | −5.09% | 22 / 22 / 19 |
| Single frame | NPU | +1.39 | +1.53 | +0.65 | −8.80% | 20 / 21 / 21 |
| Four phases | GPU | +1.47 | +1.65 | +0.62 | −9.37% | 21 / 21 / 22 |
| Four phases | NPU | +1.32 | +1.66 | +0.77 | −12.44% | 20 / 20 / 22 |
| Single frame, 2 × 2 AA | GPU | +3.48 | +3.11 | +0.72 | −1.51% | 24 / 24 / 24 |
| Single frame, 2 × 2 AA | NPU | +4.05 | +3.74 | +0.97 | −3.68% | 24 / 24 / 24 |
| Four phases, 2 × 2 AA | GPU | +2.57 | +2.49 | +0.96 | −6.72% | 21 / 21 / 24 |
| Four phases, 2 × 2 AA | NPU | +2.96 | +2.90 | +1.15 | −7.97% | 23 / 23 / 24 |

The direction of all three mean video scores also holds separately
on the 24 challenge, 16 moving and eight static cases, for every
available input type. For example, on challenge inputs without AA,
GPU gains 0.78 VMAF single-frame and 1.68 with jitter. NPU gains
0.69 and 1.57. Individual clips can regress.

**Whether to enable jitter is a different comparison.** Within the
new GPU profile, jitter reduces core motion error by 5.66% and raises
XPSNR Y by 0.21 dB on single-sample input. VMAF falls by 0.28 and
NEG improves by 0.04. With AA, adding jitter loses 2.06 VMAF on GPU
and 2.25 on NPU. All 24 core comparisons on each route lose VMAF in
that case. On the challenge group the single-sample VMAF gains from
jitter are larger, +2.45 and +2.43. Check actual motion and
[phase recovery](PHASE.md) before choosing.

## How sharp to start

With single-sample input on GPU, going from 0% to 10% adds 0.59
VMAF, 0.44 NEG and 0.05 dB Y, at a cost of 0.40% more image
error and 0.76% more motion error. At 40% those costs are 2.58%
and 3.51%. The NPU follows a similar curve. Start at 0% for
stability. Try 10% for soft images. A high video score alone
can reward visible edge enhancement.

At the **same 20% setting** against FSR 1 at 20%, GPU gives
−7.71% image error, −8.33% motion error, −0.20 VMAF, +0.45 NEG,
+0.68 dB Y. On NPU these are −10.71%, −11.98%, −0.30, +0.61 and
+0.89. Equal slider settings produce different contrast.

For a stricter comparison, keep the baseline at 20% and interpolate
the new profile's measured scores between adjacent settings at the
same aligned high-frequency contrast. Count only a unique crossing.
Each pair can use a different level. These are diagnostic estimates
within the sampled range.

| Baseline | Trial | Pairs | Image error | Motion error | VMAF | NEG | XPSNR Y (dB) |
|---|---|---:|---:|---:|---:|---:|---:|
| C9 | GPU | 20/24 | −3.95% | −8.13% | −2.33 | −1.19 | +0.32 |
| C9 | NPU | 19/24 | −7.33% | −11.98% | −2.40 | −0.97 | +0.54 |
| FSR 1 | GPU | 14/24 | −4.48% | −7.88% | −0.99 | −0.28 | +0.27 |
| FSR 1 | NPU | 14/24 | −6.92% | −11.36% | −0.95 | −0.06 | +0.44 |

C9 wins VMAF in all 20 GPU pairs and all 19 NPU pairs. The newer
filters win Y in all of the same pairs. Matching one contrast measure
doesn't equalize contrast at every spatial frequency.

## Sharpening after jitter history

Keep **20%** as a starting point for the four-phase profiles. If a pan
shimmers, try **10% or 0%**. This adjustment is small compared with
choosing the right input for jitter. It leaves the neural correction
and stored history unsharpened. The [single-frame slider](../spatial/README.md#choosing-sharpening)
acts earlier and has a larger impact on stability.

Each entry compares **0% to 20%** on the same route. Errors are paired
percentage changes. VMAF and NEG are point changes. Each render row uses
24 clips. The resampled recording rows use 12 clips each and estimate
motion from the original recording.

| Input | Route | Image % | Motion % | VMAF | NEG |
|---|---|---:|---:|---:|---:|
| 1080p core | GPU | −0.103 | −0.164 | −0.217 | −0.158 |
| 1080p core | NPU | −0.086 | −0.168 | −0.227 | −0.170 |
| 1080p core with AA | GPU | −0.061 | −0.289 | −0.243 | −0.180 |
| 1080p core with AA | NPU | −0.081 | −0.294 | −0.233 | −0.173 |
| 640 × 360 → 720p recording | GPU | −0.033 | −0.620 | −0.581 | −0.337 |
| 640 × 360 → 720p recording | NPU | −0.025 | −0.624 | −0.586 | −0.343 |
| 853 × 480 → 720p recording | GPU | −0.094 | −0.687 | −0.534 | −0.301 |
| 853 × 480 → 720p recording | NPU | −0.105 | −0.677 | −0.533 | −0.300 |

Removing display sharpening reduced motion error in 23 of 24 direct
1080p renders on both routes and in all 36 recording comparisons per
route, including the near-native test. Going from 20% to **40%** instead
increased motion error in all 36 recordings per route. At 2× on GPU
that change gained 0.545 VMAF and cost 0.666% in motion error.

Input filtering matters. On the [separate 720p renderer](SOURCES.md)
removing the 20% sharpen increased GPU image error on all 24 blurred
inputs and decreased it on all 24 resampled native inputs. Even at
0%, the jittered soft images have much more motion error than single
frame. Prefer turning jitter off in that case.

The [display sweep](evidence/temporal/display-26.json) adds 1,440
replays to 360 registered 20% controls. Use the same four-phase
replay commands with unsharpened knots and vary only `sharp=` from
0 to 0.40 in steps of 0.10. Compare all five levels from the ZeroSR root.

~~~sh
python3 temporal_bench/display_pairs.py measurements/evidence/temporal/display-26.json
~~~

## What C9 still does better

The [original continuous GPU network](../spatial/C9.md) is worth
keeping as a detail reference. At 0% on both sides it leads the new
GPU profile by 3.11 VMAF and 2.05 NEG on the 24 single-frame core
tests. At 20% on both sides it leads by 3.30 and 1.79. Its contrast
advantage survives turning off the slider. It also has more image and
motion error at both settings. Increasing sharpening alone leaves
that tradeoff unresolved.

With four phases the answer depends on the camera. Compare C9 running
its own accumulator to each new profile at the same 20% display
setting. On the core sweep C9 retains a mean advantage on both VMAF
models. On harder motion tests the gap closes and NEG favours the
new profiles. These are whole-pipeline measurements. The NPU column
includes the newer GPU history filter and on-time integer responses.

| Jittered, no AA | Route | Pairs | Image error | Motion error | Detail (pp) | VMAF | NEG | XPSNR Y (dB) |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| Core | GPU | 24 | −4.97% | −11.34% | +0.88 | −1.57 | −0.58 | +0.38 |
| Core | NPU | 24 | −7.26% | −14.35% | +0.75 | −1.73 | −0.58 | +0.54 |
| Challenge | GPU | 24 | −6.47% | −9.68% | +2.78 | −0.004 | +0.90 | +0.58 |
| Challenge | NPU | 24 | −8.55% | −13.50% | +2.03 | −0.12 | +0.94 | +0.71 |
| Extended motion | GPU | 16 | −5.94% | −7.23% | +3.67 | +0.23 | +1.04 | +0.62 |
| Extended motion | NPU | 16 | −8.21% | −11.02% | +3.58 | +0.27 | +1.22 | +0.78 |
| Rest and restart | GPU | 8 | −10.77% | −5.96% | +3.09 | +0.97 | +2.10 | +1.12 |
| Rest and restart | NPU | 8 | −11.76% | −7.54% | +3.20 | +0.92 | +2.11 | +1.21 |

## Audit

[perception-26.json](evidence/temporal/perception-26.json) contains
2,376 clip scores across 72 combinations of camera and dimensions,
including 1,296 extra slider measurements. These reuse the inputs
of the [render](evidence/temporal/continuous-26.json) and
[slider](evidence/spatial/slider-26.json) tests. A total of 36,720
frames contribute after skipping the first 14 frames in each run.
Use the source frame rate for each clip. Average deltas across clips
with equal weight. FFmpeg n9.1, libvmaf 3.2.0, standard and NEG
v0.6.1, limited-range BT.709 4:4:4 and XPSNR Y/U/V. See the
[scoring command](../temporal_bench/README.md#checking-video-scores).

Thirteen Full clips at 1280 × 720 had different output hashes on
rerender. The table records both hashes. Five extra repeats per clip differed
from the gallery by up to seven code levels and 167 pixels in a
frame. Image and motion scores (`err`, `flick2`) differed from the
original by at most 0.0001. Unblurred `flick` differed by up to
0.0002. The video scores use the gallery pixels. Omit the 13 Full comparisons with `--original-only` to check
sensitivity. Neither core single-sample column changes. Mean video
gains over Full remain positive in every group and input type.

[precursor-26.json](evidence/temporal/precursor-26.json) adds 240
replays of C9 at `081230f5` with a dispatch counter, including 120
with jitter. It uses the same input hashes, labels and 5,280 scored
frames. All 2,760 phase decisions covering these scores and the
previous frame had zero net rotation. The 48 single-frame core
replays also match the output hashes and scores for `previous20`
in the slider test. Count them once.

From the ZeroSR directory, run

```sh
video=measurements/evidence/temporal/perception-26.json
python3 spatial/video_pairs.py "$video"
python3 spatial/video_pairs.py "$video" --group challenge --original-only
python3 spatial/video_pairs.py "$video" --against single
python3 spatial/video_pairs.py "$video" --against gpu0 --profiles gpu10 gpu20 gpu40
python3 spatial/video_pairs.py "$video" --against fsr20 --profiles gpu20 npu20
python3 spatial/video_pairs.py "$video" --against previous20 --match --each
python3 spatial/video_pairs.py "$video" --against c9 --group challenge
python3 spatial/video_pairs.py "$video" --against previous0
python3 spatial/video_pairs.py "$video" --against c9 --profiles gpu20 npu20
```

Here `gpu0` and `npu0` name the spatial profiles. In a four-phase
test all routes apply 20% sharpening only to the display. The
`--against single` comparison uses the same profile and AA with
the projection centred and no history. The NPU estimate cannot
measure a missed correction or the cost of buffering a source.
