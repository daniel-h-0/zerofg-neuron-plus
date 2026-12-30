# Reconstructing motion at 1.5× · 30 December 2026

**Balanced is the reference for the [Glide follow-up](GLIDE.md).
Keep R8 as the default.**
Balanced beats Lab 13 Full on both sharp and averaged one-pixel pans
and keeps the pooled 2× gains. Firm and Stability suppress more shimmer
but hurt image accuracy near 1.5×. Subpixel travel and recovery from
missing pictures still limit the choice of a general default.

The measurements cover all 1,728 patches.

## Matched 1080p playback

Each entry is the percentage change in **image / motion** RMS error
against the original Lab 13 Full specialist. Negative is better. Pool
squared error over nine sheets and twelve moving frames before taking
the root. The last column counts paired wins on sharp 1.5× sheets.

| Profile and route | Sharp 1.5× | Averaged 1.5× | Sharp 2× | 1.5× wins of 9 |
|---|---:|---:|---:|---:|
| R8 GPU | +5.95 / +31.55 | −4.52 / +29.07 | −11.85 / −19.59 | 0 / 0 |
| R8 integer | +5.24 / +30.31 | −5.91 / +29.93 | −12.46 / −21.02 | 0 / 0 |
| Stability GPU | −20.05 / −36.15 | −7.77 / −17.94 | −13.81 / −30.12 | 9 / 9 |
| Stability integer | −20.10 / −36.59 | −8.58 / −17.34 | −14.44 / −31.82 | 9 / 9 |
| Firm GPU | −21.18 / −30.88 | −11.79 / −14.27 | −13.81 / −30.12 | 9 / 8 |
| Firm integer | −21.19 / −31.42 | −12.66 / −13.38 | −14.44 / −31.82 | 9 / 8 |
| **Balanced GPU** | **−19.94 / −26.52** | **−12.27 / −11.73** | **−13.81 / −30.12** | **9 / 7** |
| **Balanced integer** | **−20.00 / −27.14** | **−13.15 / −10.79** | **−14.44 / −31.82** | **9 / 7** |

Balanced wins both metrics on all nine averaged 1.5× sheets and wins
8 / 5 on sharp 2×. Aligned contrast on sharp 1.5× rises from 0.411
for Full and 0.478 / 0.486 for R8 to 0.631 / 0.636. The fine-detail
error drops about 19% against Full. On the last eight sharp pan draws,
motion RMS is 2.898 / 2.872 against Full's 3.279.

The inputs are luminance mosaics built from the Sintel validation
bank. Each starts with 20 stationary frames, then moves left or right
by one output pixel per frame. All profiles see the same four projection
offsets and use 20% sharpening. The target is a 2×2 average from the
double-resolution original. Each 96×84 tile contributes its 72×60
interior tracked at the known translation. Motion scores changes in
aligned error. Fine detail subtracts the four-neighbor mean. Aligned
contrast divides the cross term with target detail by target energy.
The direct sample has span one at 1.5× and two at 2× in the original.
The averaged 1.5× footprint has span three. The full checkout contains
the sampler in `temporal_bench/natural_motion.py`.

These are CPU Vulkan replays using Mesa llvmpipe. GPU means the
continuous shader route. Integer means the portable worker supplied
every reply on time. Full was rerun alongside them. Compare like with
like within these runs. The prior camera study
uses different motions and aggregation. Neither route establishes
handheld cost, real reply timing, or the quality of the optional post
filter. Single-frame inference and the spatial backbones are unchanged.

## How much comes from the network?

* **Learned feedback alone** (`motion`) takes sharp 1.5× motion RMS
  from 5.285 / 5.235 on R8 to 3.987 / 3.968. Full scores 4.018.
  This run keeps R8's phase decisions, including all seven mistakes.
* **Phase recovery** accounts for much of the remaining gain. On
  three sheets the first step looked like the next projection to
  the most recent frame, with no support from older observations.
  After rest, keep the submitted label when this happens. Stability
  (`combined`) removes all seven wrong frames, yielding 2.565 / 2.548.
  With the same update at 2× the motion head is closed. The phase
  check alone corrects six frames. When the phase stream is unchanged,
  the corresponding 2× pictures match R8 byte for byte.
* On four extra sharp moving mosaics with the integer route, R8,
  a display-only change, fixed coefficients, learned feedback,
  phase correction alone and both together score 5.283, 5.151,
  3.879, 4.055, 4.090 and 2.325 motion RMS. Fixed coefficients lose
  aligned contrast (0.473 versus 0.632 with learned feedback).
  On four averaged controls the phase check alone has no effect.
  Keeping the learned estimate in history matters.

## Learned controller and history

A 12 → 8 ReLU → 4 network (140 parameters) uses the two spatial
predictions already computed by R8, motion, fractional interpolation,
trust, contrast, curvature and current disagreement. It controls the
history fraction, gain on the present spatial correction, compensation
for detail lost to resampling and a display-only sharpening term.
Keep the unsharpened luminance and curvature as feedback. Reuse the
history bounds, cut and colour rejection. The head adds no image
samples in the per-pixel pass. It adds arithmetic. Cost is unmeasured.

The training bank used 144 streams from the Sintel training split
with horizontal, vertical, diagonal and two-pixel travel, direct and
filtered sources on both routes. Each 384×288 target combined twelve
96×96 patches, with input widths from 224 to 288. Two streams with
changing phase decisions were excluded from training. The remaining
142 yielded 3,408 sequences of 16×16 crops. For each patch, sample nine
origins with seed 70601 plus stream index and keep the first and the
one with the strongest horizontal difference variation.

Unroll twelve moving steps from the stored R8 state. Resample the
previous luminance and curvature at the measured displacement. Use
straight-through rounding on feedback and fixed R8 estimates of flow,
history support and the spatial correction. This is an approximation
during fitting. Score the actual compiled chain with feedback enabled.
CPU AdamW used seed 363157, batches of ten, gradient norm limit 1.5
and cosine decay from 0.011 to 0.0004. Minimize the sum of image MSE,
weighted adjacent change MSE and 0.7 times fine-detail MSE, subtract
weighted aligned detail, and divide by target fine energy plus 0.75.
Stability used 1,400 updates and weights 1.08 / 1.11. Detail used
1,200 updates and 0.23 / 1.22. The full checkout contains both sets of
experimental weights in `temporal_bench/recurrent.json`. The generator
in `temporal_bench/recurrent.py` also records the post-fit changes to
bounds and support. Both archives omit the experimental weights.

**Balanced, Cycle and Firm** use the Detail weights. They also require
a displacement mismatch above 0.15 source pixels before applying the
new phase veto. An eighth texel in the private phase table carries
the mean of usable motion estimates from the existing 40 probes,
their spread and directional agreement. Filter the mean when the
motion stays coherent. Release it on phase changes, repeats or
direction changes. The quad supplies this estimate to reconstruction.

Pull local displacement toward a whole output pixel only when the
scene estimate is close to that displacement, the local estimate
agrees, and support is sufficient. Above 0.15 pixels from a whole
vector there is no pull. The head can still correct the estimate.
The action fades with speed and source area. Source area is the input
pixel count divided by output pixel count. The rise covers 0.30–0.416
and the fall covers 0.48–0.55. There is no model switch at 1.5×.
The phase veto applies independently across scales.

Cycle uses the least history of these three and Firm the most.
Balanced falls between them. The earlier Travel and Narrow experiments
used per-axis rounding without temporal filtering of the global
estimate. Narrow reduced the affected range of scales. It still raised
image RMS on the averaged scrub camera from 4.375 to 5.018 on the
integer route. Balanced reduces that to 4.304 and motion RMS from
1.522 to 1.225. This is why the local rounding experiments remain
controls.

## What still fails

* **Nearby scales.** The two development mosaics use a sharp horizontal
  pan and an averaged vertical pan. Direction, content and filtering
  are confounded here. Each uses twelve input widths from 128 to 320
  at 384×288 output. At 384/260 (about 1.477×), Stability and Firm
  raise averaged vertical image error by 6.79% and 1.18% on the integer
  route. Balanced reduces it by 0.46%. All 48 Balanced cases match
  or improve R8 on image and motion. Fine error can still rise 0.32%.
  The 1.2×, 4/3×, 2× and 3× size controls match R8's display and
  history exactly on these examples. This depends on the phase votes.
* **Direction.** Twelve other 1.5× integer-route mosaics include
  vertical, horizontal, diagonal and faster translations. Pooled sharp
  motion error is 2.560 versus 2.635 for Full, with 4/6 wins. Averaged
  motion error is 1.447 versus 1.778, with 6/6 wins. Different source
  patches were used for each trajectory.
* **Fractional speed.** Twelve additional training-split mosaics use
  disjoint images outside the fit and tuning sets. Use a separate
  double-resolution target for each of the twelve moving frames.
  Compare residuals after bilinear alignment to the prior frame and
  also after four draws, when the displacement is integral for all
  six velocities. The latter needs no interpolated alignment.
  On sharp samples the adjacent errors for Full, Balanced GPU and
  Balanced integer are 1.620, 1.699 and 1.712. Stability scores 1.553
  and 1.560, but four-draw error is worse than Full for all these
  candidates. On averaged samples Balanced reduces adjacent motion
  error against Full but gives up 1.3–1.4% image accuracy against R8.
  A development subset overlapping the training draw list was
  discarded before this test. Only the disjoint subset is recorded.
  Verified that none of its 144 tile IDs overlap the 1,704 fit tiles
  or the other 336 development tiles.
* **Depth and stops.** At 384×216 → 576×324 Balanced matches R8's
  forest display byte for byte and improves both displayed image and
  filtered motion on both scrub pans. Town image error can rise 0.10%.
  The camera motion metric uses the filtered visible-pixel residual
  from the prior study. These six small controls
  do not establish native-resolution game or HUD quality.
* **Cadence.** Under each of six schedules, count wrong phase
  decisions over six clips of 25 votes. R8 → Balanced goes from
  6 to 0 in normal playback, 4 to 5 on holds, 16 to 13 on catch-up,
  21 to 21 on bursts, 27 to 19 on queued changes, and 4 to 6 on
  skips. Stability misses 12 on skips. The follow-up should train on
  genuine fractional movement and mixed visibility and distinguish
  one skipped picture from a new pan before changing defaults.

## Recheck

Run from `integration/droiddeck-dev/zerosr` in the full checkout with NumPy.
The first command verifies
the [per-draw observations](evidence/temporal/recurrent-30/pan.json)
and prints the three intervals. The second validates the
[development controls](evidence/temporal/recurrent-30/checks.json).

```sh
python3 temporal_bench/recurrent_pan.py
python3 temporal_bench/recurrent_checks.py
```

Build in an unused path with the Android NDK 28.2.13676358 shader tools
and the patched DroidDeck C++ tree. The source and optimized SPIR-V
must match the [frozen records](../temporal_bench/recurrent_travel.json).

```sh
python3 temporal_bench/recurrent_travel.py balanced "$out" --tools "$ndk/shader-tools/linux-x86_64"
LIVE_REPLAY=0 ZERO_POST_MOTION=0 ZERO_REPLAY_CACHED=0 sh "$out/temporal_bench/build_chain.sh" "$cpp" "$exe"
```

Use the same command for `travel`, `narrow`, `cycle` and `firm`, each
with separate destinations. For `r8`, `combined`, `detail` and `motion`
substitute `recurrent.py`. For a full image replay use
`recurrent_pan.py --help` and supply all executables, the
[original specialist and integer worker](FOCAL.md#replay)
and the validation bank. Limit to one sheet with `--sheet 6`.
Select llvmpipe explicitly
with both `VK_DRIVER_FILES` and `VK_ICD_FILENAMES` set to its ICD
manifest. Byte checks are specific to the render environment.

Rebuilding Balanced reproduced the measured executable byte for byte.
The new executable reproduced the complete GPU and integer frame
hashes, phases and metrics on sharp 1.5× sheet 6, averaged 1.5× sheet 1
and sharp 2× sheet 0 (zero-based). These are repeated controls.
The 1080p bank has also been used in earlier design comparisons and
does not provide a blind acceptance test. No timed work ran here.
