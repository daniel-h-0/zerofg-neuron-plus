# Fractional pans and missed pictures · 30 December 2026

**Glide beats Lab 13 Full on pooled 1.5× subpixel motion on both routes.**
It recovers much sooner after a missing picture and retains the tested
2× output of [Balanced](RECURRENT.md) byte for byte. Keep it experimental.
Balanced still resolves more fine detail, particularly on filtered input.
Repeated bursts, stops and the cost of the extra history samples remain open.

See [Crest](CREST.md) for the follow-up on detail and repeated gaps.

The [observations](evidence/temporal/recurrent-30/glide.json) are untimed
Vulkan replays on Mesa llvmpipe. GPU denotes the continuous shader.
Integer uses the portable worker with every reply delivered on time.
All arms use the same four-phase input and 20% sharpening. These results
cover reconstruction with history. The single-frame upscalers, spatial
weights, R8 default and optional post pass are unchanged. Neither the
handheld nor a real NPU deadline was tested.

## 720p to 1080p at fractional speed

Lower is better throughout. Pool squared error before taking the root.
Numbers are 8-bit luminance levels. **Adjacent** measures how the error
changes between successive moving frames after following the scene with
bilinear alignment. **Cycle** measures the change four pictures apart.
That displacement is integral, so no interpolated alignment is required.
**Fine** measures error after subtracting the four-neighbor mean.

| Input | Route | Image | Adjacent | Cycle | Fine |
|---|---|---:|---:|---:|---:|
| Sharp | Lab 13 Full | 3.481 | 3.050 | 2.384 | 3.360 |
| | Balanced GPU | 3.303 | 2.784 | 2.492 | 3.173 |
| | Balanced integer | 3.269 | 2.770 | 2.481 | 3.150 |
| | Glide GPU | 3.225 | 2.525 | 1.859 | 3.264 |
| | Glide integer | 3.190 | 2.510 | 1.849 | 3.236 |
| Averaged | Lab 13 Full | 3.287 | 2.728 | 0.989 | 3.489 |
| | Balanced GPU | 2.929 | 2.309 | 1.079 | 3.273 |
| | Balanced integer | 2.886 | 2.298 | 1.093 | 3.232 |
| | Glide GPU | 2.953 | 2.299 | 0.947 | 3.332 |
| | Glide integer | 2.910 | 2.286 | 0.947 | 3.294 |

Glide wins all six adjacent comparisons per route and footprint against
Full. It wins four of six on cycle error. Image error wins all but one
comparison, a 1.1% increase on the sharp GPU pan at −1.5 pixels per draw.
Against Balanced, averaged image error rises 0.82–0.85%. Sharp aligned
contrast falls from 0.429 / 0.446 to 0.313 / 0.324, close to Full's 0.325.
The stability improvement includes some smoothing.

Full misidentified two sharp phases and three averaged phases on the
diagonal pan. **Excluding that entire sheet**, Glide still reduces sharp
adjacent error by 7.78 / 8.36% and cycle error by 8.64 / 9.03% against
Full (GPU / integer). The remaining averaged gains narrow to 2.08 / 2.67%
and 0.85 / 1.29%. The smaller [original fractional test](RECURRENT.md#what-still-fails)
also reverses its deficit. Sharp adjacent error goes from Full's 1.620
and Balanced's 1.699 / 1.712 to 1.408 / 1.409. Cycle error goes from
1.269 and 1.330 / 1.341 to 1.024 / 1.030.

Each 1080p trajectory uses a different Sintel validation mosaic of 192
patches. Test both span-one and span-three input on each. Keep 20 frames
still, then translate for 12 frames at (0.5, 0), (−0.75, 0), (1.25, 0),
(0, −0.75), (1.25, −0.5) or (−1.5, 0) output pixels per draw. Follow the
72×60 interiors and sample a fresh 2×2 target at each position from the
double-resolution original. There are 11 adjacent and eight cycle pairs
per trajectory. Speed and scene are confounded. These patches were kept
out of the fit but used in earlier comparisons. Sintel © Blender Foundation,
www.sintel.org, CC BY 3.0. No game footage enters this score.

## Skipped pictures and stops

Advance picture content and projection by one or two extra steps during
a pan. Keep the submitted labels contiguous. The desired phase correction
is the cumulative slip modulo four. Count every wrong decision from the
first surviving picture to the end. A clean clip gets that first picture
right and stays right. RMS here measures the first surviving picture
against the true translated target on 40×40 interiors at 384×288.

| Test | Route | Wrong decisions | Clean clips | First picture RMS |
|---|---|---:|---:|---:|
| 32 development pans | Full | 88 | 1 | 5.235 |
| | Balanced integer | 83 | 0 | 5.421 |
| | Glide GPU / integer | 12 | 25 | 3.206 / 3.187 |
| 16 additional pans | Full | 43 | 2 | 5.024 |
| | Balanced integer | 40 | 1 | 4.661 |
| | Glide GPU / integer | 10 | 10 | 3.654 / 3.655 |
| 16 matched stops | Full | 0 | 16 | 2.446 |
| | Balanced integer | 0 | 16 | 2.264 |
| | Glide GPU / integer | 0 | 16 | 2.394 / 2.347 |

The additional mosaics use disjoint training-split tile IDs and were
scored after freezing Glide. Full, Balanced and Glide made 12, five and
five mistakes before the event. Glide recovered immediately on three of
eight single skips and seven of eight double skips. All 16 were correct
by the third surviving picture and stayed correct. The stop control uses
the same content and speed, freezing after six steps with jitter still
advancing. Glide settles more slowly than Balanced despite correct labels.

On the older six schedules, wrong votes per 150 decisions changed from
Balanced to Glide as follows. Normal stayed at zero, holds fell from five
to three, catch-up from 13 to zero, bursts from 21 to 19, queued changes
from 19 to zero and skips from six to two. Treat repeated bursts separately
from the isolated gaps above.

## Guarding other gains

* On nine sharp one-pixel 1.5× pans, Glide cuts image RMS by 19.38 / 19.49%
  and motion RMS by 27.73 / 28.37% against Full. Compared with Balanced,
  motion improves 1.64 / 1.68% while image error rises 0.70 / 0.63%.
  On the worst integer-route sheet the tracker initially read one pixel
  as 1.23, raising image RMS from 2.331 to 2.587. A stricter starting
  threshold reduced this to 2.336 but raised cycle error on two sharp
  fractional controls from 1.604 to 1.637. That pilot was left out.
* All nine averaged one-pixel 1.5× and nine sharp 2× frame streams match
  Balanced on each route. At 2× the motion gains over Full remain
  30.12 / 31.82%.
* Across two mosaics at twelve sizes (1.2× to 3×), all 48 comparisons
  match or improve R8 on image and motion. Fine error can rise 0.32%.
  Relative to Balanced the worst increases in image and motion error
  are below 0.006% and 0.002%. This is a sparse sweep with one sharp
  horizontal pan and one averaged vertical pan.

## Fractional motion at other scales

The [additional scale sweep](evidence/temporal/recurrent-30/glide-scales.json)
changes input resolution on the twelve small fractional clips. The targets,
labels, tile IDs, speeds and 384×288 output stay fixed. For an input pixel
of width S on the double-resolution source, integrate a centered box of
width S for the averaged samples or max(1, S − 2) for sharp samples. Score
40×40 interiors. Compare with Balanced on the same route. Each entry
is the percentage change in pooled image / adjacent / cycle RMS.

| Scale | Input | GPU | Integer |
|---|---|---:|---:|
| 1.412× | 272×204 | −2.30 / −9.23 / −17.10 | −2.75 / −9.55 / −17.38 |
| 1.477× | 260×195 | +1.66 / −12.60 / −17.47 | +1.10 / −13.00 / −17.83 |
| 1.524× | 252×189 | −1.02 / −12.14 / −13.07 | −1.62 / −12.56 / −13.43 |
| 1.600× | 240×180 | −0.39 / −10.16 / −16.44 | −0.92 / −10.55 / −16.86 |

Adjacent error improves in all 96 paired comparisons in the table. Cycle
error improves in 94, with the two losses below 0.36%. Image error is
less consistent. At 1.477× only two GPU and three integer clips beat
Balanced for image accuracy. The worst image loss anywhere is 7.90% on
the sharp 1.6× GPU pan at 1.5 pixels per step. At **1.2×, 4/3×, 2× and
3×** all 96 other pairs match Balanced byte for byte, including phase
decisions. Ratios are fixed during each replay. These checks do not
measure changing render sizes mid-pan.

A separate desktop comparison used the
same Glide executable. Eight of nine camera outputs matched Balanced.
On Station brake Glide lost 0.00676 dB and added 0.00429 codes of
flicker. Those paths have little sustained fractional travel.

## What the network contributes

Keep Glide's tracker and phase decisions fixed. Change only the accumulation
fragment on the integer path. Each column below pools the same six 1080p
motions. Each triple is image / adjacent / cycle RMS.

| Feedback | Sharp | Averaged |
|---|---:|---:|
| Balanced gains with Glide filtering | 3.188 / 2.559 / 2.286 | 2.937 / 2.296 / 1.083 |
| Glide with the fractional network output fixed at zero | 3.273 / 2.512 / 2.000 | 2.969 / 2.301 / 1.016 |
| Glide with the earlier history filter | 3.216 / 2.518 / 1.886 | 2.932 / 2.294 / 0.953 |
| Glide | 3.190 / 2.510 / 1.849 | 2.910 / 2.286 / 0.947 |

The learned output improves image and cycle error over the fixed gains
on both footprints. The extra five history taps help less. The earlier
filter still beats Full in all six pooled columns. It is the cheaper
candidate to benchmark alongside Glide if sampling cost is a concern.
The original gains give the lowest sharp fine error here (3.151), but
their averaged cycle error remains above Full's.

The base is Balanced. A ninth phase texel carries confidence in the
fractional displacement. Use agreement between tiles to enter, sustain a
supported slow pan through a weak observation, and fade local flow toward
the common displacement only when they agree. To identify missing
pictures, subtract the hypothesized projection change and compare the
remaining translation with two and three intervals of previous motion.
An older observation supporting a single slip can veto a double slip.
Bypass this inference for explicit gaps, holds and tiny voting regions.

The second 12 → 8 ReLU → 4 network adjusts retention, spatial correction,
curvature compensation and display sharpening. It shares the first head's
inputs. Five bilinear reads approximate a cubic history sample with constant
brightness preserved. Only the unsharpened estimate and curvature feed the
next update. Confidence and source area control the blend continuously.

The fit used 90 training mosaics from rows 232 through 321 of
`recurrent_skip.tile_order()`, 1,080 unique tiles across both routes,
input widths 240–272 and a 384×288 target. Draw nine 16×16 windows per
tile using seed 81350 plus mosaic index. Keep the first and the one with
greatest variation in horizontal differences. The 2,160 sequences become
2,976 with direct samples repeated. Start at stored history and unroll
12 draws with recorded motion and support, differentiable bicubic
resampling and straight-through rounding. Fit image and fine error,
aligned contrast and 1.3 times the sum of adjacent error and 0.7 times
cycle error, normalized by target fine energy plus 0.75. CPU AdamW used
seed 5534, 1,000 batches of ten, gradient norm limit 1.5 and cosine
decay from 0.013 to 0.0005. All reported scores use compiled shader
feedback. The full checkout pins the weights and shader digests in
`temporal_bench/recurrent_glide.json`.

## Recheck

Run from `integration/droiddeck-dev/zerosr` in the full checkout. The first command
uses NumPy to check the observations and recompute the tables. For builds
use NDK 28.2.13676358, the patched DroidDeck C++ tree and fresh destinations.
Use the [Full executable and worker](FOCAL.md#replay) and
[Balanced build](RECURRENT.md#recheck). Run renders with both `VK_DRIVER_FILES` and `VK_ICD_FILENAMES` set to the llvmpipe ICD.

```sh
python3 temporal_bench/glide_results.py
python3 temporal_bench/recurrent_glide.py "$out" --tools "$ndk/shader-tools/linux-x86_64"
LIVE_REPLAY=0 ZERO_POST_MOTION=0 ZERO_REPLAY_CACHED=0 sh "$out/temporal_bench/build_chain.sh" "$cpp" "$exe"
python3 temporal_bench/recurrent_subpixel.py "$bank" "$worker" "$exe" "$row" --route worker --sheet 4
python3 temporal_bench/recurrent_skip.py "$bank" "$worker" "$full" "$balanced" "$exe" "$clip" --index 0
```

For the three controls above, add `--control original`, `--control constant`
or `--control prior_filter` when staging. Use sheets 0–5 with and without
`--covered`. Use skip indices 0–31, or 0–15 with `--extra` or `--stop`.
The clean Glide rebuild reproduced the measured executable, the complete
sharp sheet 4 integer output and the four arms of skip clip 0, including
phase streams and metrics. Hash equality is specific to this environment.
