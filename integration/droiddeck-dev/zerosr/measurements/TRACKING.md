# ZeroSR R7 · separating the tracker from the network

A fast pan can make an advancing picture look like a repeat. In one
Ace Combat 7 clip the R6 tracker misread 14 of 57 successive camera offsets.
R7 got all 57 right. With NPU corrections that reduced image error by 37.3%
and motion error by 48.4% on that window. The two builds used the same
network and the same rendering filter. Only three of the 24 windows
had any tracking mistakes on R6.

**Keep the default single-frame.** Use GPU at 0% extra sharpening with
a varying input size. At a stable size NPU is an option if one buffered
source frame is affordable and its replies arrive in time. Keep four-phase
history with 20% display sharpening available for games with reliable
projection offsets and visible aliasing. Compare both ways on filtered
inputs. At 1.5× in this set adding history increased motion error on
nine of twelve recordings on each route.

All measurements here use **laptop Vulkan**. NPU represents aligned
integer replies on every draw. There is no handheld timing or correction
coverage measurement here. The private viewer (local captures only)
has the individual pictures. The [reported grid and grain](EXTINCTION.md)
are a different comparison using original camera samples.

## Same pictures, three questions

1. Can the released Lab 13 and the continuous path each infer the order?
   Count the combined CPU and shader rotation after the first seven
   submissions. No phase label from the scorer goes back to either build.
2. What changes if Lab 13 Full is given the right order? The measured
   R7 order already agrees with the labels on all 1,016 decisions. Use
   the [fixed-order Full control](PANEL.md) on those exact inputs.
3. Which network gives a better reconstruction through the same filter?
   Run the old corrections through the R7 display, with identical history,
   limits and sharpening. The old NPU control uses its original residual
   bytes. At zero correction the two filters agreed byte for byte on
   six 24-picture sequences, including an odd size.

The first two tests compare against Full, the GPU specialist, even for
the new NPU. The third also compares against the previous NPU network.
The previous release receives a 20% setting in both modes. Its
[single-frame draw](LEARNED.md#same-processor-same-input-physical-thor)
bypasses display sharpening. The new path uses 0% for centered input
and 20% with jitter. Zero sharpening keeps the learned correction at
full strength.

Twelve Ace Combat 7 and Skyrim recordings furnish both sets of test
windows. They are filtered resamples of captured footage. At 2×,
640 × 360 sits inside 960 × 540. At 1.5×, 852 × 480 sits inside
1280 × 720. [Symmetric padding](../temporal_bench/specialist_window.py)
selects the 1080p networks without disturbing sample locations, and is
removed before scoring. The reference windows are 1280 × 720 and
1278 × 720. Scores start at frame index 14. There are 848 scored
pictures per route after warm-up. The preceding frame contributes to
the first motion comparison.

Image and motion are percent changes in RMS luma error and its change
along reference motion estimates. Negative is better. Motion estimates
use the same accepted sites on both sides. Each clip has equal weight.
Detail is the difference in high-frequency contrast aligned with the
reference, in percentage points. Higher can include overshoot. NEG
is the point change in VMAF NEG. The last column counts lower image
and motion errors out of twelve.

### Against Lab 13 Full

| Scale | Current | Lab 13 Full | Image | Motion | Detail | NEG | Lower image / motion |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: |
| 2× | GPU single | Centered | +1.00% | −2.28% | +1.05 | +0.90 | 1 / 10 |
| 2× | NPU single | Centered | +1.30% | −3.40% | +1.07 | +1.13 | 0 / 12 |
| 2× | GPU jitter | Automatic | −9.66% | −5.88% | +9.66 | +4.05 | 12 / 5 |
| 2× | GPU jitter | Known | −5.90% | +0.95% | +7.71 | +2.35 | 12 / 2 |
| 2× | NPU jitter | Automatic | −9.59% | −6.38% | +9.67 | +4.01 | 12 / 7 |
| 2× | NPU jitter | Known | −5.80% | +0.40% | +7.71 | +2.30 | 12 / 5 |
| 1.5× | GPU single | Centered | −2.84% | −0.08% | +7.52 | +2.32 | 12 / 6 |
| 1.5× | NPU single | Centered | −2.46% | +0.86% | +8.51 | +2.51 | 12 / 3 |
| 1.5× | GPU jitter | Automatic | −9.77% | −6.34% | +4.98 | +2.52 | 12 / 6 |
| 1.5× | GPU jitter | Known | −5.82% | +0.18% | +3.59 | +1.38 | 12 / 3 |
| 1.5× | NPU jitter | Automatic | −9.66% | −6.20% | +5.54 | +2.57 | 12 / 6 |
| 1.5× | NPU jitter | Known | −5.69% | +0.33% | +4.14 | +1.43 | 12 / 3 |

With the two trackers running, both new history paths beat Full on
image error across all 24 windows. Giving Full the correct order takes
away much of the gap and reverses the mean motion ranking. Check the
counts too. A small number of large changes can dominate the mean.

### Comparing networks within R7

| Scale | Current | Lab 13 weights | Image | Motion | Detail | NEG | Lower image / motion |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: |
| 2× | GPU single | Full | +1.76% | +0.81% | +1.73 | +0.52 | 0 / 2 |
| 2× | NPU single | Full | +2.07% | −0.34% | +1.75 | +0.74 | 0 / 9 |
| 2× | NPU single | NPU | −1.44% | −11.40% | −8.23 | −1.48 | 7 / 12 |
| 2× | GPU jitter | Full | +0.72% | +1.44% | +2.46 | +0.62 | 1 / 1 |
| 2× | NPU jitter | Full | +0.83% | +0.88% | +2.47 | +0.57 | 3 / 3 |
| 2× | NPU jitter | NPU | −0.24% | −3.36% | −1.79 | −0.35 | 7 / 12 |
| 1.5× | GPU single | Full | −3.89% | +2.03% | +9.50 | +2.93 | 12 / 1 |
| 1.5× | NPU single | Full | −3.50% | +3.01% | +10.49 | +3.12 | 12 / 0 |
| 1.5× | NPU single | NPU | +0.88% | +2.26% | +4.63 | +1.15 | 6 / 4 |
| 1.5× | GPU jitter | Full | −0.54% | +2.17% | +5.88 | +1.32 | 11 / 0 |
| 1.5× | NPU jitter | Full | −0.40% | +2.32% | +6.43 | +1.37 | 9 / 0 |
| 1.5× | NPU jitter | NPU | +0.08% | +1.23% | +3.75 | +0.64 | 9 / 0 |

At 2×, Full has lower centered image error on every recording even
with the same display filter. Both continuous networks retain more
contrast at a separation of two pixels and less at one. Measure against
both historical networks when judging NPU. The 2× Lab 13 NPU has considerably more
aligned contrast than Full and more error in motion.

### What the spatial corrections contribute

**The continuous networks lower image error on all 96 route, mode
and recording combinations.** With jitter, they raise motion error
on all 48. The reference here is the R7 filter receiving a zero
spatial prediction. This weighs the benefit of the network separately
from the benefit of four-phase accumulation.

The [control](evidence/temporal/tracking-controls-27.json) sends
four bytes of 128 per input pixel on each draw, at full correction
strength. Setting `grid_strength` to zero
would also turn off the fade towards bilinear on quiet areas in
single mode. As above, the two modes use different input samples.
Compare across the four networks **within** one mode.

In the private gallery (local captures only), choose **More
comparisons** and one of the four **Isolate** pairs. A shows the
zero prediction. B shows the same mode with the GPU or NPU network.
Try the grid and grain table alongside the fine error view. The
[display record](evidence/temporal/tracking-control-frames-27.json)
adds the independent video scores and 48 lossless sequence hashes.
The first scored frame is 14. Frame 13 contributes to the saved pixel
digest and the motion score.

Report mean changes against zero over twelve windows at each size.
Aligned means one-pixel contrast in percentage points. Other is the
RMS of fine detail perpendicular to the reference signal. Grain is
the fine error on quiet reference tiles. See the
[definitions](#detail-grain-and-the-grid). The last column counts
clips with lower RMS image error and lower motion error separately.

| Scale | Mode | Weights | Image | Motion | Aligned | Other | Grain | Lower image / motion |
|---|---|---|---:|---:|---:|---:|---:|---:|
| 2× | Single | Full | −4.79% | +1.24% | +9.94 | +26.60% | +0.02% | 12 / 1 |
| 2× | Single | Lab NPU | −1.31% | +13.93% | +13.89 | +49.86% | +0.28% | 6 / 0 |
| 2× | Single | R7 GPU | −3.11% | +2.05% | +7.79 | +20.69% | +0.34% | 12 / 1 |
| 2× | Single | R7 NPU | −2.83% | +0.89% | +7.68 | +20.66% | +0.41% | 12 / 2 |
| 2× | Jitter | Full | −2.30% | +0.28% | +3.08 | +4.42% | +0.03% | 12 / 4 |
| 2× | Jitter | Lab NPU | −1.22% | +4.76% | +4.75 | +12.57% | +0.75% | 6 / 0 |
| 2× | Jitter | R7 GPU | −1.60% | +1.72% | +4.33 | +9.82% | +0.14% | 12 / 0 |
| 2× | Jitter | R7 NPU | −1.50% | +1.16% | +4.32 | +9.85% | +0.17% | 12 / 0 |
| 1.5× | Single | Full | −2.40% | +0.04% | +6.40 | +10.39% | +0.21% | 6 / 5 |
| 1.5× | Single | Lab NPU | −6.53% | +0.90% | +6.55 | +7.26% | +0.04% | 12 / 6 |
| 1.5× | Single | R7 GPU | −6.17% | +2.04% | +10.84 | +16.17% | −0.04% | 12 / 5 |
| 1.5× | Single | R7 NPU | −5.83% | +2.99% | +12.26 | +19.07% | −0.08% | 12 / 3 |
| 1.5× | Jitter | Full | −0.88% | −0.30% | +1.54 | +0.92% | +0.14% | 12 / 8 |
| 1.5× | Jitter | Lab NPU | −1.36% | +0.76% | +2.23 | +3.61% | +0.31% | 11 / 1 |
| 1.5× | Jitter | R7 GPU | −1.42% | +1.86% | +5.79 | +10.24% | +0.16% | 12 / 0 |
| 1.5× | Jitter | R7 NPU | −1.28% | +2.01% | +6.66 | +12.09% | +0.14% | 12 / 0 |

In 1.5× jitter, Full recovers less contrast and contributes less
unaligned detail. R7’s extra texture is most visible in the all-pixel
measure. Its effect on quiet-tile grain is small compared with the
[original defect](EXTINCTION.md#the-reported-crops). At 2× in single
mode, Full adds **more** unaligned detail than either continuous
network. Compare the [sharp translated samples](PAN.md#isolating-the-spatial-network)
before drawing conclusions about a directly rendered game. These
recordings were resampled and the motion estimates are approximate.

### Adding history to the same route

| Scale | Current | Control | Image | Motion | Detail | NEG | Lower image / motion |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: |
| 2× | GPU jitter | Own centered | −10.53% | −3.07% | +7.57 | +5.63 | 12 / 7 |
| 2× | NPU jitter | Own centered | −10.74% | −2.51% | +7.56 | +5.37 | 12 / 7 |
| 1.5× | GPU jitter | Own centered | +5.22% | +14.39% | +0.83 | −2.55 | 6 / 3 |
| 1.5× | NPU jitter | Own centered | +4.89% | +13.38% | +0.40 | −2.70 | 6 / 3 |

A centered render and a shifted render here are different source
samples from the same reference. In the [original game gallery](CAMERA.md)
the side marked single still contains projection jitter, with history
disabled. The distinction matters when choosing a default.

## Detail, grain and the grid

At 2×, the single-frame GPU result has **more contrast at two pixels
but less at one pixel** than Full. That remains true when the two
networks share the same display path. A two-pixel difference can even
miss an alternating pattern completely. The two distances answer
different questions.

With history and correct labels the current routes have more aligned
contrast and lower fine error than Full at both scales. They also have
a bigger component of that fine error unrelated to the reference
contrast. This can show up as extra texture. In smooth regions alone
the mean grain, grid and change errors are slightly lower. Individual
locations can still look better on Full. The [original samples](EXTINCTION.md)
and these filtered windows have different inputs and different masks.

**How to read the table.** Compare the output and recorded reference
at the same position. At distance one or two subtract the average of
four axial neighbors from each pixel. The **1 px** and **2 px** columns
give the slope of output differences against reference differences,
in percent. **Fine** is the RMS error of the one-pixel differences.
**Other** is what remains of that RMS error after projecting out the
reference differences once over the whole recording. Real texture at
a different strength, displaced edges, ringing and noise can all
contribute. A high contrast score alone can reward overshoot.

Use the same reference mask on every route. A 12 × 12 tile and its
two-pixel border must span at most 12 luma levels. On those sites,
**grain** is the one-pixel difference of the error. **Grid** measures
the repeating component of error with a period of two pixels at
2× or three at 1.5×. Subtract a plane estimated using six-pixel
strips before comparing phase averages. Random errors can also
produce a small grid score. **Change** uses successive errors at the
same screen position where both tiles qualify. These three columns
are RMS luma levels out of 255. In total 1,986,624 tiles and 1,865,248
pairs qualify across both scales, counted once across routes.
Average each column equally over twelve windows per scale. Full
jitter here uses the correct labels.

| Scale | Path | 1 px | 2 px | Fine | Other | Grain | Grid | Change |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| 2× | Full single | 29.9% | 54.0% | 5.523 | 2.796 | 0.827 | 0.124 | 1.049 |
| 2× | Full network in R7 single | 30.3% | 53.3% | 5.463 | 2.677 | 0.824 | 0.121 | 1.017 |
| 2× | GPU single | 28.1% | 55.1% | 5.521 | 2.547 | 0.827 | 0.120 | 1.018 |
| 2× | NPU single | 28.0% | 55.1% | 5.516 | 2.533 | 0.828 | 0.120 | 1.019 |
| 2× | Full jitter | 26.1% | 54.9% | 5.413 | 2.275 | 0.865 | 0.121 | 1.104 |
| 2× | GPU jitter | 34.3% | 62.6% | 5.192 | 2.741 | 0.837 | 0.118 | 1.075 |
| 2× | NPU jitter | 34.3% | 62.6% | 5.190 | 2.736 | 0.837 | 0.118 | 1.075 |
| 1.5× | Full single | 45.9% | 68.2% | 4.809 | 3.046 | 0.761 | 0.194 | 0.858 |
| 1.5× | Full network in R7 single | 44.1% | 66.2% | 4.849 | 2.909 | 0.751 | 0.193 | 0.832 |
| 1.5× | GPU single | 48.6% | 75.7% | 4.763 | 3.073 | 0.748 | 0.192 | 0.831 |
| 1.5× | NPU single | 50.0% | 76.7% | 4.738 | 3.143 | 0.748 | 0.191 | 0.831 |
| 1.5× | Full jitter | 43.7% | 73.0% | 4.801 | 2.831 | 0.837 | 0.215 | 1.016 |
| 1.5× | GPU jitter | 50.1% | 76.6% | 4.614 | 3.130 | 0.801 | 0.207 | 0.977 |
| 1.5× | NPU jitter | 50.9% | 77.1% | 4.608 | 3.182 | 0.800 | 0.207 | 0.977 |

### How much texture reaches the display?

On detailed tiles at 1.5× with jitter, the NPU network recovers more
of the reference contrast than Full through the same filter. It also
produces **12.2% more unaligned texture**. The resulting fine error is
almost identical. That makes fine error alone a poor test for the
grain that prompted the [original comparison](EXTINCTION.md).

Use the same 12 × 12 tiles and two-pixel border as above. Group them by
the luma range of the reference. Quiet spans at most 12 levels, middle
spans over 12 through 32 and detailed spans over 32. Pool tiles across
all scored frames, giving a longer recording more weight. Each scale
has 993,312 quiet, 510,758 middle and 1,147,626 detailed samples.
The reference has 0.848, 1.543 and 9.481 levels of fine contrast
respectively. Contrast here means RMS of the one-pixel differences.

All three networks use the R7 filter and tracker. Quiet and Detailed
give **output contrast** in those bands. The remaining columns use
only detailed tiles. Aligned is the output slope against the reference.
Other is RMS after subtracting that scaled reference. Error uses the
unscaled reference. Excess counts tiles where fine contrast exceeds
the reference by more than half a luma level. This can catch strong
halos or texture on a few tiles even when contrast is low on average.

| Scale | Mode | Network | Quiet | Detailed | Aligned | Other | Error | Excess |
|---|---|---|---:|---:|---:|---:|---:|---:|
| 2× | Single | Full | 0.278 | 4.572 | 22.21% | 4.059 | 8.419 | 0.79% |
| 2× | Single | GPU | 0.276 | 4.302 | 19.91% | 3.866 | 8.521 | 1.46% |
| 2× | Single | NPU | 0.277 | 4.280 | 19.99% | 3.837 | 8.501 | 2.01% |
| 2× | Jitter | Full | 0.288 | 4.747 | 27.63% | 3.959 | 7.922 | 0.35% |
| 2× | Jitter | GPU | 0.291 | 4.941 | 28.38% | 4.144 | 7.955 | 1.53% |
| 2× | Jitter | NPU | 0.291 | 4.933 | 28.41% | 4.133 | 7.947 | 1.87% |
| 1.5× | Single | Full | 0.404 | 5.633 | 36.25% | 4.463 | 7.513 | 0.59% |
| 1.5× | Single | GPU | 0.411 | 6.062 | 40.10% | 4.722 | 7.386 | 2.20% |
| 1.5× | Single | NPU | 0.417 | 6.237 | 41.73% | 4.822 | 7.333 | 2.87% |
| 1.5× | Jitter | Full | 0.373 | 5.814 | 41.03% | 4.321 | 7.066 | 0.31% |
| 1.5× | Jitter | GPU | 0.382 | 6.396 | 44.96% | 4.768 | 7.069 | 1.88% |
| 1.5× | Jitter | NPU | 0.384 | 6.518 | 45.94% | 4.849 | 7.055 | 2.32% |

**Does a grid persist?** At each fixed screen location, require four
consecutive quiet frames. In each frame compare the RMS of the
detrended phase means in the output to the RMS in the reference.
At each size, none of the 852,967 overlapping windows on either
R7 route or Full through R7 exceeded the reference by 0.25 level in
all four frames. At 1.5× the original Full jitter display did so in
332 windows with auto phase and 330 with the correct phase. Its
largest sustained excess was 1.289 levels in Ace Combat 7 Wing K1, frames 37–40,
tile column 18, row 50, counting from zero.

This test misses isolated flashes, patterns moving across tiles and
grids on high-contrast surfaces. Measuring the grid of the error gives
a different answer. R7 NPU jitter at 1.5× has 9,090 windows with grid
error over 0.5 level in all four frames. Even a completely smooth
output can score that way when the target itself has a pattern. Both
thresholds are diagnostics, without a claim about visibility at normal
viewing distance. The [display sums and counts](evidence/temporal/visible-detail-27.json)
also cover the first NPU output, the original Full and its known-order
control. These are the R7 filtered replays. Use the original camera
samples for the canopy and sky.

### Colour grain

With the correct jitter order, **both R7 routes have lower whole-picture
colour error and less grain and grid in smooth areas in all 24 comparisons
with Full**. Both also have more fine colour variation unrelated to the
reference across the whole picture in all 24 comparisons. A sky can look clean
while a tree or a cockpit edge looks rough. Most of this second effect
persists with Full's weights in the R7 display filter. For example, at
2× the unaligned error goes from 0.488 to 0.599 with that filter change
and to 0.610 with the new GPU weights.

The [colour measurements](evidence/temporal/tracking-colour-27.json)
pool squared errors equally across (R − B) / 2 and (2G − R − B) / 4
before taking roots. These units differ from the luma table. Image,
one-pixel contrast, fine and other cover the whole picture. The last
three columns use only the 12 × 12 tiles where **each** reference RGB
channel spans at most 12 levels including the border. Both sizes have
864,890 tiles and 805,660 successive pairs from the same recordings.
The change score compares errors at fixed screen positions. It does
not follow moving objects.

| Scale | Path | Image | 1 px | Fine | Other | Grain | Grid | Change |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| 2× | Full single | 1.742 | 16.4% | 1.508 | 0.634 | 0.347 | 0.046 | 0.480 |
| 2× | GPU single | 1.730 | 17.1% | 1.499 | 0.626 | 0.346 | 0.045 | 0.469 |
| 2× | NPU single | 1.730 | 17.0% | 1.499 | 0.621 | 0.346 | 0.045 | 0.469 |
| 2× | Full jitter | 1.696 | 11.4% | 1.524 | 0.488 | 0.385 | 0.049 | 0.487 |
| 2× | Full network in R7 jitter | 1.553 | 20.4% | 1.431 | 0.599 | 0.362 | 0.046 | 0.484 |
| 2× | GPU jitter | 1.554 | 20.8% | 1.430 | 0.610 | 0.362 | 0.046 | 0.484 |
| 2× | NPU jitter | 1.553 | 20.8% | 1.429 | 0.607 | 0.362 | 0.046 | 0.484 |
| 1.5× | Full single | 1.281 | 34.5% | 1.326 | 0.772 | 0.335 | 0.081 | 0.427 |
| 1.5× | GPU single | 1.262 | 35.7% | 1.309 | 0.760 | 0.332 | 0.081 | 0.421 |
| 1.5× | NPU single | 1.260 | 36.4% | 1.304 | 0.766 | 0.332 | 0.081 | 0.421 |
| 1.5× | Full jitter | 1.406 | 22.9% | 1.385 | 0.571 | 0.375 | 0.089 | 0.461 |
| 1.5× | Full network in R7 jitter | 1.269 | 33.5% | 1.290 | 0.688 | 0.357 | 0.085 | 0.457 |
| 1.5× | GPU jitter | 1.255 | 35.5% | 1.281 | 0.721 | 0.357 | 0.085 | 0.457 |
| 1.5× | NPU jitter | 1.254 | 35.9% | 1.279 | 0.726 | 0.357 | 0.085 | 0.457 |

## What sharpening changes

**Use 0% if crawling detail bothers you.** It leaves the network fully
active. At 2× on GPU, going to 20% brings single-frame contrast at
one pixel from 28.1% to 30.7%, just above Full's 30.3% in the same
display filter. It also raises unaligned fine error by 9.0%.
Sharpening cannot reproduce Full's rendering of fine strokes.

These are the **changes from 0% to 20%** on each route. Image,
motion, other and grain are percent changes. The contrast column is
in percentage points. Each row averages twelve paired recordings.
The two sizes come from the same recordings.

| Scale | Route | Image | Motion | 1 px contrast | Other | Grain |
|---|---|---:|---:|---:|---:|---:|
| 2× | GPU single | +0.83% | +3.29% | +2.62 | +8.96% | +0.019% |
| 2× | NPU single | +0.71% | +2.59% | +1.95 | +7.07% | +0.185% |
| 2× | GPU jitter | +0.06% | +0.61% | +0.47 | +1.56% | +0.011% |
| 2× | NPU jitter | +0.05% | +0.62% | +0.47 | +1.55% | +0.012% |
| 1.5× | GPU single | +1.09% | +3.30% | +3.90 | +8.39% | −0.050% |
| 1.5× | NPU single | +1.14% | +2.92% | +3.44 | +7.22% | +0.024% |
| 1.5× | GPU jitter | +0.16% | +0.69% | +0.82 | +1.88% | +0.020% |
| 1.5× | NPU jitter | +0.18% | +0.68% | +0.81 | +1.81% | +0.022% |

At 20% all 48 single-frame pairs increased image and motion error.
With history, motion error rose in all 48 pairs and image error fell
in 20. The jitter slider acts on the final display and has very little
effect on quiet areas. Average grid changes stayed under 0.1% in each
jitter row. For the reported canopy and sky, the
[reconstruction changes](EXTINCTION.md#the-reported-crops) matter much
more. Keep the [20% jitter preset](PERCEPTION.md#sharpening-after-jitter-history)
available for extra contrast, especially on softer inputs.

The [sharpening ledger](evidence/temporal/levels-27.json) adds 3,392
scored pictures. Run the same padded windows again with `sharp=0.20`
and `temporal=0`, then `sharp=0` and `temporal=1` on the shifted inputs.
For NPU supply each input size and 1920 × 1080 to the integer worker.
Use strength 20 and `knots=` for single, 0 and `acc_knots=` for history.
Extract the center before scoring. Include picture 13 in the output
digest and as the predecessor for motion. Measure detail from picture
14 with the same reference masks. The repeat at 0% single reproduced
all 48 output hashes and detail sums. Both temporal settings used
identical phase decisions and identical NPU replies.

## What the tracker changes

The [phase pass](../compositor/jsr_acc_phase.frag) writes seven pixels.
In the continuous path it now uses agreement of current and previous
luma probes to override the vote for a repeat. Zero optical motion on
its own can also come from camera movement cancelling the projection
step. During a broad pan with a weak motion estimate the pass checks
whether a proposed relabelling has evidence from earlier samples, and
whether the current vote contradicts it. Established offsets on large
movements can still recover from a bad first label. Small moving windows, gaps
and recent repeats retain the [earlier recovery logic](PHASE.md).
The revision adds no texture reads, allocations, dispatches or passes.
Its cost on Adreno is unmeasured.

| Clean recording | Scale | Decisions | Lab 13 Full wrong | R6 wrong | R7 wrong |
|---|---:|---:|---:|---:|---:|
| Clouds F1 | 2× | 57 | 15 | 5 | 0 |
| Clouds F1 | 1.5× | 57 | 31 | 14 | 0 |
| Clouds H4 | 2× | 53 | 21 | 0 | 0 |
| Flight K2 | 2× | 53 | 2 | 0 | 0 |
| Flight K2 | 1.5× | 53 | 2 | 0 | 0 |
| Skyrim Lab 13 pan | 1.5× | 33 | 3 | 3 | 0 |
| Other 18 windows | Both | 710 | 0 | 0 | 0 |
| All | Both | 1,016 | 74 | 22 | 0 |

### Repeats, missing pictures and bad labels

Use ten disturbances per window. Seven change picture delivery, including
a growing queue and a catch-up. Three shift the submitted label by
one, two or three positions. The first schedule informed development.
The early and late trials move all ten events to a different draw.
Count every incorrect decision from the disturbance onward. A wrong end
means the last available decision was wrong. It says nothing about
longer recovery. The 720 replays reuse the same 24 windows.

| Schedule | Post-event votes | Wrong R6 → R7 | Wrong after six more pictures | Wrong on last picture / 240 | Wrong before the event |
|---|---:|---:|---:|---:|---:|
| Development | 7,448 | 407 → 226 | 251 → 76 | 13 → 0 | 60 → 0 |
| Early | 9,368 | 581 → 358 | 368 → 144 | 12 → 2 | 0 → 0 |
| Late | 5,608 | 400 → 271 | 221 → 96 | 19 → 2 | 100 → 0 |

A separate test starts with the label one, two or three positions
ahead, omits every fourth, seventh or eleventh submission, or combines
each bad start with a gap every seventh submission. A gap preserves
the new labels, including the jump. Each row has 72 trials. Count
all decisions from lock onward.

| Start test | Decisions | Full wrong | R6 wrong | R7 wrong | Ending wrong, Full / R6 / R7 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Bad first label | 3,048 | 292 | 218 | 174 | 0 / 3 / 0 |
| Gaps | 2,528 | 167 | 94 | 40 | 2 / 1 / 0 |
| Both | 2,570 | 334 | 274 | 243 | 2 / 3 / 0 |

### Where the tracker still struggles

A deliberately difficult [camera generator](../temporal_bench/tracking_replay.py)
pans, turns, starts, brakes, oscillates or rolls a textured image.
Three sizes and three visible regions include motion close to the
frequency of the camera offsets. In 54 clean runs, errors fell from
370 to 21 of 1,998, with two endings still wrong. After an injected
fault, wrong decisions fell from 3,637 to 3,392 of 7,253. At the last
picture, 121 of 270 were still wrong, down from 140. These are stress
cases used in development. In particular the clean recording score
cannot establish recovery on a skipped picture.

In the [larger stress set](PHASE.md) R7 gives back a little ground.
Twelve of the 2,582 replays changed decisions. Eleven incurred a total
of 20 extra mistakes and the double repeat in `b_rest` improved by three.
The biggest cost was eight extra misses on the shifted window
in `b_whip` (mask 13, 1120 × 551). Both builds got all 19,614 pre-event decisions right.

| Larger stress set | Wrong / 93,207 | Wrong after six | Wrong on last picture | Runs with any mistake |
|---|---:|---:|---:|---:|
| R6 | 2,264 | 664 | 18 | 767 |
| R7 | 2,281 | 666 | 18 | 767 |

On the separate sparse-region set R7 got all 1,332 unshifted
decisions right and missed 627 of 1,944 after a shift. Keep a
single-frame option for games with unreliable labels.

## Independent image and motion checks

Four fresh renders use the same [camera, reference and arrival
schedule](../temporal_bench/tracking_holdout.py) for all builds.
Each has 36 pictures at 1344 × 756, with 64 samples per reference
pixel and a HUD. Six input sizes include 2×, 1.5×, an uneven stretch,
two odd sizes and near-native rendering. Full selects the specialist
at the two exact ratios and the release continuous fallback elsewhere.
Both raw raster samples and
2 × 2 coverage resolves are included. These give 48 settings per row.
The worker replies follow their own input when a picture repeats.
Motion uses the renderer's motion vectors and visibility. A skipped
interval contributes to image error alone.

| Input | Route | Image vs Full | Motion vs Full | Detail | Lower image / motion | Wrong Full / R7 |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Centered | GPU | −2.95% | −2.49% | +3.12 | 48 / 32 | — |
| Centered | NPU | −5.13% | −6.06% | +3.68 | 48 / 43 | — |
| Clean | GPU | −6.15% | −8.91% | +6.15 | 47 / 43 | 0 / 0 |
| Clean | NPU | −7.64% | −11.72% | +6.56 | 48 / 47 | 0 / 0 |
| Delayed | GPU | −8.34% | −22.22% | +7.61 | 39 / 45 | 235 / 149 |
| Delayed | NPU | −9.56% | −24.15% | +7.97 | 40 / 47 | 235 / 149 |
| Irregular | GPU | −8.79% | −21.23% | +8.08 | 39 / 43 | 426 / 291 |
| Irregular | NPU | −9.88% | −22.81% | +8.44 | 40 / 44 | 426 / 291 |

Each jitter row counts 1,392 votes. Delayed repeats are followed by
a catch-up. The irregular trial varies the backlog from zero to three
pictures. The direct and coverage subsets each have 24 trials.

| Add history | Route | Image vs single | Motion vs single | Detail | Lower image / motion |
| --- | --- | ---: | ---: | ---: | ---: |
| Direct | GPU | −5.95% | −10.78% | +1.82 | 24 / 22 |
| Direct | NPU | −5.28% | −10.38% | +1.79 | 24 / 22 |
| Coverage | GPU | −3.41% | −8.05% | +1.42 | 21 / 20 |
| Coverage | NPU | −2.78% | −7.18% | +1.14 | 21 / 18 |

The [pan with known motion](PAN.md) reveals a different failure.
On sharp 1.5× input, the R7 history filter loses ground to Full after
the pan begins, even after it finds the right phase on every draw.

## Reproduction and checks

The desktop Vulkan effects chain passed validation on 1,684 regular
frames and 1,866 frames in the direct R8 run. The Android library
passed the app's ABI check. An offline Turnip compile for Adreno 740
reports 2,860 → 2,968 instructions for the seven-pixel pass. Both use
48 registers and 200 category 5 instructions, with two waves per core
and no spills. These are static compiler counts.

The [replay ledger](evidence/temporal/tracking-27.json) checks
the R6 chart, recorded, clean, camera and moving control digests.
The [display ledger](evidence/temporal/tracking-models-27.json)
keeps the per-recording scores and hashes for the actual pictures in
the comparison. As in the [earlier repeat check](PHASE.md),
a few GPU draws can change on replay. Reuse scores only for identical
output. Measure a changed draw again and retain the earlier result in
its own ledger. In the repeated comparison using a common display
filter, 21 of 96 outputs differed. All were 1.5× Full GPU controls.
They repeated the same phase decisions and differed by less than
0.000025 levels in either image or motion RMS. The [detail measurements](evidence/temporal/tracking-detail-27.json)
and [fresh camera trials](evidence/temporal/tracking-quality-27.json)
each identify the specific inputs they use.

Audit the saved results without game assets from the ZeroSR directory
with Python and NumPy.

~~~sh
e=measurements/evidence/temporal
python3 temporal_bench/tracking_pairs.py "$e/tracking-27.json"
python3 temporal_bench/phase_trace.py "$e/tracking-27.json"
python3 temporal_bench/tracking_models.py "$e/tracking-models-27.json"
python3 temporal_bench/tracking_controls.py "$e/tracking-controls-27.json"
python3 temporal_bench/tracking_detail.py "$e/tracking-detail-27.json"
python3 temporal_bench/visible_detail.py "$e/visible-detail-27.json"
python3 temporal_bench/tracking_colour.py "$e/tracking-colour-27.json"
python3 temporal_bench/tracking_levels.py "$e/levels-27.json"
python3 temporal_bench/tracking_quality.py "$e/tracking-quality-27.json"
~~~

For fresh trials use the R6 and R7 host chains in that order.
Run `tracking_replay.py "$r6" "$r7"` for generated camera faults.
For game footage add `--footage SIZE DIRECTORY` and `--schedule`
with `stress`, `early` or `late`. Use
[tracking_starts.py](../temporal_bench/tracking_starts.py) with
`panel-placement-26.json`, Full, R6, R7, both input roots and a new
output file. The [independent renders](../temporal_bench/tracking_holdout.py)
take the renderer, scorer, R6, R7, Full and integer worker, in order.
To verify the actual display files add `--frames` and the frame root
to the models check. To rebuild the contrast bands and persistent grid
counts, run `visible_detail.py` with a new filename alongside the
existing ledger and `--frames` followed by that same frame root.
It verifies every contributing sequence and checks quiet grain and
grid energy against the independent detail record.
To recalculate colour from the displayed files, run
`tracking_colour.py` with a new output name beside the saved ledgers,
`--frames` pointing to the frame root and `--cache` pointing to a fresh
scratch directory.

The [zero-correction replay](../temporal_bench/tracking_controls.py)
also accepts a fresh ledger path in the same directory followed by
`--render "$r7" "$root20" "$root15"`. Use the registered clip roots,
each containing `<clip>/truth.rgba` and the files `in.rgba` and
`labels.txt` under `<clip>/<size>/<mode>/`. The rerender needs the matching OpenCV
build and checks the reference correspondence hash for every clip.
For the viewer, run
[tracking_control_frames.py](../temporal_bench/tracking_control_frames.py)
with a new output ledger path beside the controls, a fresh frames
directory, the R7 chain and the two input roots. This needs Pillow,
WebP and FFmpeg with libvmaf and XPSNR. The script verifies the input
and output hashes, scores each video and checks each decoded RGB frame.
The 1,696 new images share the existing frame layout. Include them
when building the panel with `--controls`. The original recordings and
local builds are private and are excluded from the review archive.
