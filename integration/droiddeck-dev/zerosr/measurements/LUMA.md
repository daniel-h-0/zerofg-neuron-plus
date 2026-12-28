# Full’s original single-frame luma test · 27 December 2026

**Full still has an advantage on these pictures.** At 2× the continuous
GPU and NPU models trail Full by 0.239 and 0.129 dB respectively. At
1.5× the gaps are 0.256 and 0.127 dB. These are arithmetic averages
of the four PSNR differences. The largest gap occurs on a box-filtered
source. The NPU narrowly wins on the 2× center sample, even though its
absolute error on strong edges is higher.

Each row shows luma PSNR in dB. Higher is better. The two Full rows
reproduce all eight previously reported values to four decimals.

| Enlargement | Model | Center | Blend | Area | Bicubic |
|---|---|---:|---:|---:|---:|
| 2× | Grid20 Full | 30.4585 | 31.6524 | 32.0685 | 31.8774 |
| 2× | Continuous GPU | 30.3976 | 31.3225 | 31.7077 | 31.6733 |
| 2× | Continuous NPU | 30.5011 | 31.4262 | 31.8239 | 31.7911 |
| 1.5× | Grid15 Full | 30.7632 | 32.9535 | 33.9772 | 33.9864 |
| 1.5× | Continuous GPU | 30.6081 | 32.6508 | 33.6479 | 33.7508 |
| 1.5× | Continuous NPU | 30.7340 | 32.7602 | 33.7816 | 33.8951 |

The one-pixel high-pass signal tells us more than the average. At 2× the
amount aligned with the reference averages 17.4% for Full, 14.5% on GPU
and 15.0% on NPU. At 1.5× it is 37.0%, 33.3% and 34.2%. The continuous
models have **less** unaligned signal on average here, yet higher total
high-pass error in all eight cells. They miss some real detail. Noise
on a particular sky, grid patterns and motion still require the
[original camera test](EXTINCTION.md). For the same crops in motion, see the [registered pan](PAN.md).
A network trained to improve this table should also face the
[game windows](TRACKING.md).

## Same reconstruction for every network

**Full's network leads on sharp center samples and blends at both
sizes.** The continuous NPU network leads on area and bicubic inputs
at both sizes. Pooling these together nearly cancels the difference
on NPU. Averaging the four PSNR differences gives +0.008 dB at 2×
and −0.026 dB at 1.5× against Full. GPU trails by 0.102 and 0.154 dB.

Here all four columns use the [R8 display](RAMPS.md) with the same
five samples, contrast limits and quiet-area filter. Zero supplies
no learned correction. Full supplies its output-pixel correction.
GPU and NPU supply their interpolated continuous corrections.
PSNR is in dB. Higher is better.

| Scale | Input | Zero | Full | GPU | NPU |
|---|---|---:|---:|---:|---:|
| 2× | Center | 30.2935 | **30.6106** | 30.3976 | 30.5012 |
| 2× | Blend | 31.0130 | **31.5107** | 31.3225 | 31.4262 |
| 2× | Area | 31.2131 | 31.7767 | 31.7077 | **31.8239** |
| 2× | Bicubic | 31.1135 | 31.6120 | 31.6733 | **31.7910** |
| 1.5× | Center | 30.7563 | **31.1283** | 30.6081 | 30.7340 |
| 1.5× | Blend | 32.4119 | **32.8946** | 32.6508 | 32.7602 |
| 1.5× | Area | 33.0032 | 33.6262 | 33.6478 | **33.7815** |
| 1.5× | Bicubic | 32.9615 | 33.6254 | 33.7508 | **33.8950** |

On sharp 1.5× input, the GPU correction beats Zero on **none of
the nine sheets** and the NPU correction wins on three. Full wins
on all nine. This agrees with the direction of the
[moving test](PAN.md#isolating-the-spatial-network). At 2× all three
networks beat Zero on every sheet for every input.

The first clamp limits the cubic interpolation to its five taps,
before adding the learned correction. Removing just that clamp
increases PSNR on every area and bicubic sheet and lowers it on
every center sheet, with all three networks at both sizes. For
example, at 1.5× NPU gains 0.130 dB on area but loses 0.465 dB on
center. Keep the limit in the default path. A global increase in
contrast risks amplifying the very aliasing the network has to remove.

The [matched test](../spatial/matched_luma.py) subtracts Full's
fixed cubic base before clipping. It rounds the remaining correction
to a byte around 128 with step 0.46/127, as in the two Grid heads.
Using the unrounded value changes every Full score by less than
0.003 dB. The other two routes still quantize their knots before
interpolation. These are floating-point luma tests. For a Vulkan
comparison with color and motion see [registered game windows](TRACKING.md#comparing-networks-within-r7).
The [ledger](evidence/spatial/matched-luma-27.json) includes the
individual sums for nine consecutive groups of 192 patches, in
the same order as the pan test. The `_open` variants retain the
final corner-aware clamp and all other controls. Repeating all 80
cells on the CPU changed PSNR by less than 0.000005 dB from CUDA.

## Can four corrections carry Full's answer?

**Yes on these stills, if we already have Full's predictions.** Fitting
the four shared knots to Full's correction changes the final PSNR by
less than 0.003 dB in each of the eight pooled comparisons. On the
sharp 1.5× case this is much smaller than the 0.52 dB gap from GPU to
Full and the 0.39 dB gap from NPU to Full. Keep the compact format
while testing how the networks predict the correction.

Both columns use the same R8 filter. Full stores one signed correction
per output pixel. Fit stores four quantized knots per input pixel and
applies the same taper as the continuous GPU network. PSNR uses the
same 1,728 validation pictures. The last column measures how far the
interpolated correction itself is from Full's unrounded correction
before filtering, in levels out of 255.

| Scale | Input | Full dB | Fit dB | Correction RMS difference |
|---|---|---:|---:|---:|
| 1.5× | Center | 31.1283 | 31.1302 | 0.310 |
| 1.5× | Blend | 32.8946 | 32.8956 | 0.245 |
| 1.5× | Area | 33.6262 | 33.6285 | 0.195 |
| 1.5× | Bicubic | 33.6254 | 33.6271 | 0.160 |
| 2× | Center | 30.6106 | 30.6122 | 0.160 |
| 2× | Blend | 31.5107 | 31.5112 | 0.140 |
| 2× | Area | 31.7767 | 31.7770 | 0.131 |
| 2× | Bicubic | 31.6120 | 31.6130 | 0.125 |

The [projection](../spatial/project_full.py) runs Full on each input.
At 1.5×, sliding its last layer one pixel at a time covers all four
possible alignments. This gives samples at 1/6, 1/2 and 5/6 along
each cell axis. Fit one shared quadratic lattice to all alignments
by least squares. At 2×, sample at 1/4 and 3/4 and regularize the
underdetermined fit by adding 0.001 to the diagonal of the normal
matrix on each axis. The reference picture enters only at scoring.

Each fit can see the entire input. A small network has to predict
the knots locally, at every scale and through motion. This test
cannot establish that it can match Full in a game. The
[ledger](evidence/spatial/project-full-27.json) keeps each of the
nine sheets separate. No single sheet changed by more than 0.015 dB.
CPU and CUDA reproduced each pooled PSNR within 0.000002 dB.
Run `python3 spatial/project_full.py "$bank" "$work/projected.json"`
from ZeroSR, adding `--device cuda` for the second run and using a
different output path.

## Where the contrast goes

On clean, point-sampled stripes **Full is closer to the target at
moderate frequencies**. Both continuous models exaggerate contrast
and add harmonics there. **NPU recovers the most contrast on fine
stripes** and has the lowest total error in that band. All three
models vary with position. A fixed pattern in the source can come
out differently as it passes over the output grid.

Use the same R8 display with no sharpening or history. Each entry
gives **Full / GPU / NPU** in percent. Contrast is the average gain
at the target frequency. Aim for 100%. Lower is better for the other
three columns. Variation measures how much that tone's amplitude and
phase vary from pixel to pixel. Remaining includes harmonics and
brightness shifts. Total error also includes the error of the mean
response. Pool powers before taking RMS relative to the ideal signal.

| Scale | Stripes | Contrast | Variation | Remaining | Total error |
|---|---|---:|---:|---:|---:|
| 1.5× | Broad | 98.3 / 110.5 / 106.8 | 2.0 / 2.7 / 2.4 | 6.3 / 11.6 / 11.8 | 7.1 / 16.7 / 14.3 |
| 1.5× | Fine | 64.6 / 79.0 / 80.7 | 28.6 / 31.4 / 30.9 | 12.4 / 10.8 / 10.1 | 57.2 / 47.5 / 44.2 |
| 2× | Broad | 95.7 / 112.2 / 107.9 | 1.6 / 2.4 / 2.8 | 7.2 / 13.3 / 14.4 | 9.4 / 18.9 / 17.2 |
| 2× | Fine | 62.6 / 71.7 / 75.6 | 27.7 / 29.8 / 28.1 | 10.6 / 11.8 / 11.5 | 56.2 / 51.0 / 46.1 |

The excess on broader stripes persists either side of 1.5×. Going
from 47 to 48 to 49 pixels across a 72-pixel target gives 110.6%,
110.5%, 110.2% on GPU. Filtering the input matters. For a full
source-pixel box at 1.5× the broad-band gains are 91.7%, 102.9%,
100.1%. Reducing all corrections would cost genuine detail.

The [sweep](../spatial/response.py) projects twelve equally spaced
phases onto sine and cosine at each of the inner 48 × 48 pixels.
The target is the exact box integral over each output pixel. The
table uses a peak of 88 levels about 127.5, six directions, three
broad frequencies (0.090–0.243 cycles per input pixel along the
faster axis) and four fine frequencies (0.303–0.482). The
[results](evidence/spatial/response-27.json) also cover peaks of
4 and 22, area sampling, adjacent scales and three frequencies
beyond the source Nyquist limit. The latter can alias at input.
Keep them separate. These are synthetic single-frame probes.
Use [the camera test](EXTINCTION.md) for actual grid artifacts.

Run `python3 spatial/response.py "$work/response.json"` from ZeroSR.
Add `--show --peak 22` to read the saved sweep at lower contrast.
The recorded CPU run and an independent CUDA evaluation agreed
within 0.015 percentage points on every pooled gain and RMS value.

## Grain and weak lines on the same picture

**The continuous models pass more of a faint line and more of a regular
noise pattern.** The difference from Full is larger at 1.5×. This is a
single-frame test at 0% sharpening through the same R8 filter. It isolates
what happens to noise already present in a source. The
[canopy and sky replay](SURFACES.md#matching-the-two-screenshots) also
tests the grid created by combining different exposures.

The table uses quiet regions on all 1,728 sharp centre samples. Lower RMS
means less of the injected grain, checkerboard or stripes reaches the
output. Gain is the percentage of the desired line pattern recovered,
with 100% ideal. Fine error includes any distortion or lost contrast.
The NPU results use simulated integer inference.

| Scale | Correction | Grain RMS | Checker RMS | Stripes RMS | Broad gain | Fine gain | Fine error RMS |
|---|---|---:|---:|---:|---:|---:|---:|
| 1.5× | Full | 1.297 | 0.598 | 1.113 | 90.3% | 70.4% | 0.714 |
| 1.5× | R8 GPU | 1.339 | 0.630 | 1.160 | 92.6% | 74.1% | 0.706 |
| 1.5× | R8 NPU | 1.341 | 0.719 | 1.171 | 92.4% | 78.3% | 0.689 |
| 2× | Full | 1.275 | 0.522 | 1.036 | 88.1% | 64.5% | 0.789 |
| 2× | R8 GPU | 1.280 | 0.524 | 1.044 | 91.1% | 66.9% | 0.771 |
| 2× | R8 NPU | 1.277 | 0.550 | 1.043 | 90.4% | 71.5% | 0.721 |

Pooling both sizes, R8 NPU passes 14% more checkerboard than Full
(0.640 vs 0.561 levels out of 255). It recovers 7.4 percentage points
more fine contrast. With a box-filtered background the difference is
similar at 0.631 vs 0.558 and 74.8% vs 67.3%. With all regions included,
the differences in grain increase. For the sharp samples, random noise
measures 1.485 on GPU and 1.474 on NPU against 1.411 on Full.

The [response data](evidence/spatial/noise-28.json) include nine shapes
between 1.02× and 4×, including two with one axis at native resolution.
For each exposure, map the observed input to codes 3 through 252 so
that adding a probe never clips. Reconstruct six times and subtract
the clean output. Three probes add ±2 codes as independent signs, a
checkerboard or alternating rows or columns. Two add a rounded sinusoid
with amplitude √8 at 0.23 or 0.41 cycles per input pixel. Its random
phase and orientation stay the same for a given crop.

For a line, project the output difference onto the exact integral of
the sinusoid over each output pixel. A gain above 100% can arise near
native scale even when a scaler simply retains the point sample.
The probes are added **after** sampling the background. For each
exposure the same 42 × 42 region per crop gives 3,048,192 pixels.
Quiet means a 5 × 5 range of at most eight codes in the unperturbed
target (1,801,100 pixels). Busy means at least 32 (547,578). Pool energy
before taking square roots. These are incremental responses before the
final display rounding. This test cannot measure the absolute accuracy
of the picture, visible shimmer or the origin of a game’s noise.

Run [noise_response.py](../spatial/noise_response.py) from ZeroSR. Use
the first command to inspect, the second to repeat, or add `--gpu` and
`--npu` with matching candidate headers to include another pair.
The reference check compares input bytes and weight hashes, then reports
the largest numerical differences on the common routes.

```sh
base=measurements/evidence/spatial/noise-28.json
python3 spatial/noise_response.py "$base"
python3 spatial/noise_response.py "$bank" "$work/noise.json" --reference "$base"
```

## What happens to a thin moving line

**Full can preserve more line contrast even as the newer network
reduces the error.** A line narrower than one output pixel can also
disappear in the input before any scaling takes place. To separate
these effects, compare only cases in which all three observations
show the line. On the high-contrast, point-sampled 0.75-pixel line at
2×, that leaves 128 of 192 poses. The other 64 have at least one
completely flat source image. At 1.5×, 140 poses keep the line.

The table shows **image RMS / change RMS / aligned detail %** on those
visible poses. A one-pixel pan moves the sample grid horizontally or
vertically. Measure the same world pixels after removing that known
translation. Lower is better for the first two numbers. A perfect
reproduction would score 100% on aligned detail and zero on both
errors. A completely erased line can look stable by the second measure.

| Width 0.75, step 128 | Full in R8 | R8 GPU | R8 NPU reference |
|---|---:|---:|---:|
| 1.5× point | 19.17 / 20.37 / 54.7 | 20.11 / 21.03 / 45.7 | 18.24 / 18.76 / 49.0 |
| 2× point | 23.49 / 25.11 / 31.2 | 22.62 / 18.61 / 15.0 | 20.69 / 15.52 / 18.6 |
| 1.5× area | 12.78 / 5.11 / 40.1 | 12.74 / 5.68 / 37.6 | 11.67 / 5.30 / 43.6 |
| 2× area | 16.79 / 6.32 / 18.0 | 16.79 / 6.43 / 16.4 | 15.78 / 5.78 / 19.7 |

With full source coverage, every line stays visible. On the 2× area
input the NPU passes slightly more of the signal than Full. On the 1.5×
area input it also raises the RMS overshoot beyond the two levels from
0.78 to 1.24.

The [line test](../spatial/stroke_probe.py) integrates each step or
stripe exactly over the unit output pixel. It compares that target with
a single point or the whole source footprint, rounding only the source
to bytes. Each of 12 shapes gets 12 directions, eight offsets and both
polarities. The step height is either 8 or 128 levels about 128. Use
the same R8 reconstruction with no extra sharpening or history.
The NPU path simulates integer inference. Full appears at 1.5× and 2×
only. The measured band extends 3.5 output pixels beyond each edge
within the central 46 × 46 window.

The [measurements](evidence/spatial/strokes-28.json) retain the
aggregates over every pose, including the ones where an input is flat.
The split is based on the input bytes alone. Average squared errors
over the three registered views for image RMS, and the two changes
from the first view for motion. Pool over pixels before taking the root.
Project the output high-pass on the target high-pass for aligned detail,
using the centre minus the average of the four neighbours as in the
[grain test](#grain-and-weak-lines-on-the-same-picture). `outside` measures
excursions beyond the two luminance levels of the ideal edge.

Run from the ZeroSR directory in a training environment. Add
`--gpu` and `--npu` with trial headers to keep all controls and include
both new networks on the same observations.

```sh
base=measurements/evidence/spatial/strokes-28.json
python3 spatial/stroke_probe.py "$base" --show
python3 spatial/stroke_probe.py "$work/strokes.json" --batch 12 --reference "$base"
```

## Moving the same picture at 35 sizes

**The sharp 1.5× loss is unusually sensitive to the source sampling
grid.** At 64 × 64 into 96 × 96 both R8 networks lose to Zero on image
error. At 63 × 63 and 65 × 65 both narrowly beat it. All three are
more accurate at each neighbouring size, including Zero, which has no
network. An exact 1.5× centre sample sees one fine texel. Nearby sizes
usually see parts of two along each axis, which softens the input.
This test alone cannot attribute a discontinuity to a model switch.
See also [one-pixel changes to game resolution](RESIZING.md).

For each entry read **image PSNR in dB / translation error in levels**.
Higher PSNR and lower translation error are better. Full supplies its
byte correction to the same R8 filter, only at its two trained scales.

| Input | Exposure | Zero | Full | GPU | NPU reference |
|---|---|---:|---:|---:|---:|
| 48 × 48 | Center | 30.187 / 6.769 | 30.489 / 6.967 | 30.285 / 7.122 | 30.373 / 6.894 |
| 63 × 63 | Center | 31.552 / 6.181 | — | 31.555 / 6.690 | 31.655 / 6.573 |
| 64 × 64 | Center | 30.621 / 7.582 | 30.997 / 7.314 | 30.481 / 8.146 | 30.599 / 7.962 |
| 65 × 65 | Center | 31.746 / 5.823 | — | 31.753 / 6.309 | 31.852 / 6.206 |
| 48 × 48 | Area | 31.108 / 2.766 | 31.655 / 2.962 | 31.593 / 3.174 | 31.699 / 3.105 |
| 64 × 64 | Area | 32.873 / 2.565 | 33.489 / 2.574 | 33.521 / 2.866 | 33.648 / 2.851 |

On centre samples GPU improves PSNR over Zero at 32 of 34 enlarged
sizes and NPU at 33. GPU also loses at 64 × 63. Only 10 and 12
sizes improve translation error. On area samples both networks improve
PSNR at every size, by 0.562 and 0.670 dB on average. Translation
error falls at just 2 and 4 sizes. This matters when choosing a
sharpening level. A thinner stroke may be easier to see and still
change more as the camera pans.

The [test](../spatial/scale_pan.py) uses the same 1,728 validation
crops. Average each 2 × 2 footprint to form a fixed target. Integrate a
box one fine texel wide for Center or the entire source pixel for Area.
Shift the camera one output pixel horizontally, then vertically from
the same starting point. Align the three 46 × 46 interiors exactly.
Measure RMS change from the unshifted prediction, pooled over both
directions. Image error includes all three positions. Inputs and
targets round once to bytes, with ties to even. The output is floating
point. All three predictions are single frames without history.

The [ledger](evidence/spatial/scale-pan-27.json) includes ten unequal
axis pairs and one native bypass check. For eight adjacent square
sizes it also records the mean square change from the preceding size,
including the effect of changing the source sampling. Run
`python3 spatial/scale_pan.py "$bank" "$work/scale-pan.json" --device cuda`
from ZeroSR. Use `--gpu` or `--npu` with an alternate weight header
to compare a candidate. With `--stride 18`, CPU and CUDA inputs
matched exactly and PSNR agreed within 0.00003 dB.

Add `--decode-sweep` to run each prediction through the filter at
50%, 75%, 100% and 125% correction strength. The [same controls](#reproduction-in-the-workspace)
as in the still test distinguish a neutral prediction from turning
correction off. Each resize compares the same crop, network and setting
at the two sizes. The native size bypasses the filter at every setting.

## What was compared

Use the same 1,728 validation patches from the nine held-out frame
windows, each 192 × 192. All source types and the 96 × 96 target come
directly from those pixels. The target averages blocks of 2 × 2.
The center input uses the middle sample of each 3 × 3 block at 1.5×
and the middle 2 × 2 of each 4 × 4 block at 2×. Area averages the
whole block. Blend averages those two inputs. Bicubic downsamples
the unrounded target with antialiasing. Round each input and target
once to eight bits.

Each network uses its own reconstruction. Compare floating-point
output before display rounding. Full uses its original single-frame
evaluation. The continuous models use zero additional sharpening,
quantized corrections and the grayscale form of the contrast control.
NPU uses the simulated integer path and assumes every reply arrives.
There is no history, color, motion, start-up, device timing or latency
in this test.

Discard a six-pixel border on all sides. Pool squared errors over
1,728 × 84 × 84 pixels per cell before taking PSNR. The
[ledger](evidence/spatial/validation-27.json) uses keys 4 and 3 for
the source block widths. Error measures use 8-bit levels.

- `mae` is mean absolute error. `edge_mae` uses reference sites
  differing by more than 5% of full scale from their 3 × 3 mean.
- For both output and target subtract the mean of the four immediately
  adjacent pixels. `contrast` is the projection coefficient of the
  output signal on the target. `other` is the RMS after removing
  that projection. `fine` is the RMS difference of the two signals.

## Reproduction in the workspace

Use the adjacent `ideas/neural_upscale` tree containing the original
`direct15` and `matched` sources and both Full weight files. Prepare
the verified bank following `networks/SINTEL.md in the ZeroSR repository`. The
[scorer](../spatial/validation_luma.py) loads both continuous models
directly from the checked-in headers and checks the Full baseline.
Run with NumPy and PyTorch from the ZeroSR directory. Use a fresh
output path. Omit `--device cuda` for CPU.

```sh
python3 spatial/validation_luma.py "$bank" "$work/luma.json" --device cuda --prior
python3 spatial/validation_luma.py "$bank" "$work/ramp.json" --device cuda
python3 spatial/matched_luma.py "$bank" "$work/matched.json" --device cuda
```

To compare a trial pair, point `$trial` at a separate tree containing
`compositor/zsr_weights.h` and `npu_sr/knot_weights.h`. This adds both
trials to the run and checks the original weights against the saved
comparison. It leaves the installed headers alone.

```sh
python3 spatial/matched_luma.py "$bank" "$work/matched-trial.json" \
  --trial "$trial" --decode-sweep --device cuda
```

`--decode-sweep` also works without trial weights. Suffixes `_50`, `_75`
and `_125` change the strength of the decoded correction in percent.
Unsuffixed results use 100%. Display sharpening stays at 0% throughout.
`zero` sends a neutral prediction through the full filter. `disabled`
sets the strength to zero, which also turns off the quiet-area blend
and restores cubic interpolation there. Only the first control isolates
the contribution of the network.

The first table uses the R7 display for the continuous paths.
Omit `--prior` for the
[R8 display](RAMPS.md). On the [same validation set](evidence/spatial/validation-ramp-27.json)
the change in PSNR was under 0.0001 dB in each of the sixteen continuous
results. All eight Full results were identical. This comparison uses
exactly the same weights and simulated integer replies.

The original continuous checkpoints reproduced both headers byte for
byte. Reading the headers back restores zero-mean filters and introduced
less than 0.000003 dB difference in this run. Small floating-point
differences across machines are expected.

Sintel © copyright Blender Foundation | www.sintel.org |
[CC BY 3.0](https://creativecommons.org/licenses/by/3.0/) ·
[sharing terms](https://durian.blender.org/sharing/) ·
[Xiph images](https://media.xiph.org/sintel/). Luma crops were resampled
for evaluation. Only numerical results are included.
