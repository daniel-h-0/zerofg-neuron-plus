# Reef · diagonal motion and skipped frames · 31 December 2026 UTC

[Cove](COVE.md) follows this trial and revisits both reverse controls,
the neighboring sizes and genuine triple losses.

**Keep the shipping profiles unchanged.** Reef improves both directions
of the primary sharp 1.5× pan over [Wake](WAKE.md). It restores some
of the missing detail and clears the five wrong phases on each of
Cross 43 and Rotate 43. Balanced still reproduces more of the target
contrast. The reverse pan on a second sheet shows a cost in cycle
error, and three consecutive missing pictures are difficult to identify.

Brake is the intermediate control. Both trials use the same network
weights, full-resolution fragment shaders, single-frame path and
worker interface as Wake. Only four-phase reconstruction changes.
GPU means the shader route under software Vulkan. Integer uses
on-time host worker results. Neither measures performance on a phone.

## Detail at 1280 × 720 → 1920 × 1080

The camera moves (+1.25, −0.5) output pixels per arrival or its exact
reverse over the same 192 validation patches. Twenty still arrivals
precede twelve measured ones. Sharpening stays at 20%. Image, adjacent,
four-arrival cycle and fine errors are RMS in 8-bit luma units. Contrast
is the fraction of aligned target texture. One is ideal. Residual measures
the remaining high-frequency error after fitting contrast. A reduction
alone can also indicate smoothing.

| Direction | Route | Method | Image ↓ | Adjacent ↓ | Cycle ↓ | Fine ↓ | Contrast ↑ | Residual ↓ |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Forward | Both | Lab 13 Full | 4.83527 | 4.75549 | 4.79503 | 4.49949 | 0.27108 | 2.51413 |
| Forward | GPU | Balanced | 4.01170 | 3.49398 | 4.46531 | 4.11837 | 0.39026 | 2.68653 |
| Forward | GPU | Wake | 3.71806 | 2.88101 | 2.78261 | 3.87741 | 0.34477 | 1.94491 |
| Forward | GPU | Reef | 3.71136 | 2.87898 | 2.78010 | 3.87479 | 0.34501 | 1.94187 |
| Forward | Integer | Balanced | 3.98495 | 3.47993 | 4.44304 | 4.10418 | 0.40130 | 2.72956 |
| Forward | Integer | Wake | 3.68930 | 2.85981 | 2.75420 | 3.84256 | 0.35476 | 1.96322 |
| Forward | Integer | Reef | 3.68238 | 2.85755 | 2.75221 | 3.83970 | 0.35506 | 1.96019 |
| Reverse | Both | Lab 13 Full | 3.67292 | 3.49971 | 3.08377 | 4.04008 | 0.32735 | 2.11293 |
| Reverse | GPU | Balanced | 3.63807 | 3.59691 | 3.64218 | 3.93640 | 0.39906 | 2.45582 |
| Reverse | GPU | Wake | 3.33311 | 2.81451 | 2.18732 | 3.70210 | 0.37122 | 1.82874 |
| Reverse | GPU | Reef | 3.32033 | 2.80845 | 2.17369 | 3.69488 | 0.37277 | 1.82800 |
| Reverse | Integer | Balanced | 3.61656 | 3.57859 | 3.64217 | 3.92014 | 0.41022 | 2.50032 |
| Reverse | Integer | Wake | 3.30527 | 2.79366 | 2.18064 | 3.66540 | 0.38202 | 1.85111 |
| Reverse | Integer | Reef | 3.29243 | 2.78782 | 2.16773 | 3.65827 | 0.38358 | 1.85067 |

Relative to Wake, Reef recovers about 0.5–0.6% of the remaining
forward contrast gap to Balanced and 5.5–5.6% in reverse, measured
as (Reef − Wake) / (Balanced − Wake). All four primary errors and
residual fall on both routes in both directions. Reef also beats
Lab 13 Full on all five primary measures. Watch smooth gradients,
grain and periodic patterns separately. These metrics cannot rule
out a visible grid.

Both averaged directions and the other 17 wide pans match Wake
exactly. The 24 small pans, eight intermediate cases, 108 ratio
checks and 36 delivery orders also match. On the wide controls
the improvement is concentrated in one pan. Averaging in the other
five or eight dilutes the gain.

| Sharp set | Route | Image Δ | Adjacent Δ | Cycle Δ | Fine Δ | Contrast Δ |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| 9 pans | GPU | -0.0120% | -0.0046% | -0.0057% | -0.0052% | +0.0038% |
| 9 pans | Integer | -0.0124% | -0.0052% | -0.0046% | -0.0057% | +0.0045% |
| 6 pans | GPU | -0.0460% | -0.0184% | -0.0443% | -0.0184% | +0.0168% |
| 6 pans | Integer | -0.0487% | -0.0208% | -0.0352% | -0.0205% | +0.0195% |

### How history follows diagonal motion

Brake shortens the early step when its larger component points to
overshoot. Reef retains that correction. When the smaller component
is below about half a pixel, Reef nudges each axis toward its nearest
half-sample by at most 49% of the distance. That adjustment fades as
the distance increases. On larger diagonals a new track instead gets
up to 1.4% extra horizontal travel and 2.6% less vertical travel.
Both adjustments fade on overshoot. The shader uses a continuous blend,
with the existing scale, texture and motion confidence checks. It never
selects a direction by sign or switches models at a ratio boundary.

The extra forward diagonals match Wake. At the same speed on sheet 2
in reverse, contrast rises 2.19–2.29%, fine error falls 0.83% and
adjacent error falls 0.52%. Cycle error rises **0.42–0.47%** and
residual rises 0.26%. On the steeper sheet 5 reverse pan, image and
cycle errors increase by less than 0.008%. Report these separately.

### Brake repeat and neighboring sizes

Brake changes only the quad vertex shader. Every field matched Wake
on the 2,256 original cases, including both routes where available.
The evidence includes per-group counts and digests of the repeated
rows with normalized route names. The verifier recomputes those
digests against the original measurements before reusing any row.
It also checks the separate Brake measurements from Wake on the
primary pans. The four additional cases below retain the original
independent Brake observations.

These tests keep the camera path, 1080p target and patches fixed.
Changes are relative to Wake. The last column compares Reef with
Balanced. Lower error and higher aligned contrast are preferable.

| Input | Direction | Route | Image Δ | Adjacent Δ | Cycle Δ | Fine Δ | Contrast Δ | Contrast gap to Balanced |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1248 × 702 | Forward | GPU | -1.060% | -0.380% | -1.370% | -0.552% | +1.367% | -16.213% |
| 1248 × 702 | Forward | Integer | -1.081% | -0.391% | -1.422% | -0.573% | +1.376% | -15.872% |
| 1248 × 702 | Reverse | GPU | +0.000% | +0.000% | +0.000% | +0.000% | +0.000% | -8.400% |
| 1248 × 702 | Reverse | Integer | +0.000% | +0.000% | +0.000% | +0.000% | +0.000% | -7.948% |
| 1312 × 738 | Forward | GPU | -0.804% | -0.736% | -1.193% | -0.474% | +0.961% | -14.653% |
| 1312 × 738 | Forward | Integer | -0.792% | -0.736% | -1.245% | -0.463% | +0.909% | -14.463% |
| 1312 × 738 | Reverse | GPU | +0.050% | +0.011% | +0.066% | +0.017% | -0.020% | -15.836% |
| 1312 × 738 | Reverse | Integer | +0.055% | +0.011% | +0.090% | +0.019% | -0.023% | -15.720% |

At 1312 × 738 forward, Reef improves on Brake itself by 0.75–0.78%
in contrast and 0.78–0.85% in cycle error. In reverse it gives back
0.066–0.091% in cycle error relative to both controls. At 1248 × 702
in reverse it reproduces Wake and still trails Balanced on all five
measures. These fixed sizes leave in-flight resizing open.

### Taper · a narrower range for the same correction

Taper is a host diagnostic. It delays the ramp from 1.11–1.23 to
1.20–1.24 pixels of travel on the larger axis. This restores Wake's
exact reverse output at 1312 × 738. On the primary sharp pan the
contrast improvement over Wake shrinks to 0.04–0.06% forward and
0.18–0.19% in reverse. The sheet 2 reverse cycle regression remains.
Keep this separate from the Android builds.

| Taper input | Motion | Route | Adjacent Δ vs Wake | Cycle Δ vs Wake | Contrast Δ vs Wake |
| --- | --- | --- | ---: | ---: | ---: |
| 1280 × 720 | Sheet 4 · +1.25, -0.5 | GPU | -0.061% | -0.094% | +0.051% |
| 1280 × 720 | Sheet 4 · +1.25, -0.5 | Integer | -0.061% | -0.075% | +0.043% |
| 1280 × 720 | Sheet 4 · -1.25, +0.5 | GPU | -0.045% | -0.172% | +0.189% |
| 1280 × 720 | Sheet 4 · -1.25, +0.5 | Integer | -0.038% | -0.143% | +0.183% |
| 1280 × 720 | Sheet 2 · +1.25, -0.5 | GPU | +0.000% | +0.000% | +0.000% |
| 1280 × 720 | Sheet 2 · +1.25, -0.5 | Integer | +0.000% | +0.000% | +0.000% |
| 1280 × 720 | Sheet 2 · -1.25, +0.5 | GPU | -0.499% | +0.412% | +2.167% |
| 1280 × 720 | Sheet 2 · -1.25, +0.5 | Integer | -0.501% | +0.444% | +2.092% |
| 1280 × 720 | Sheet 5 · +1, -0.75 | GPU | +0.000% | +0.000% | +0.000% |
| 1280 × 720 | Sheet 5 · +1, -0.75 | Integer | +0.000% | +0.000% | +0.000% |
| 1280 × 720 | Sheet 5 · -1, +0.75 | GPU | +0.000% | +0.000% | +0.000% |
| 1280 × 720 | Sheet 5 · -1, +0.75 | Integer | +0.000% | +0.000% | +0.000% |
| 1248 × 702 | Sheet 4 · +1.25, -0.5 | GPU | -0.186% | -0.947% | +0.858% |
| 1248 × 702 | Sheet 4 · +1.25, -0.5 | Integer | -0.182% | -0.985% | +0.859% |
| 1248 × 702 | Sheet 4 · -1.25, +0.5 | GPU | +0.000% | +0.000% | +0.000% |
| 1248 × 702 | Sheet 4 · -1.25, +0.5 | Integer | +0.000% | +0.000% | +0.000% |
| 1312 × 738 | Sheet 4 · +1.25, -0.5 | GPU | -0.736% | -1.193% | +0.961% |
| 1312 × 738 | Sheet 4 · +1.25, -0.5 | Integer | -0.736% | -1.245% | +0.909% |
| 1312 × 738 | Sheet 4 · -1.25, +0.5 | GPU | +0.000% | +0.000% | +0.000% |
| 1312 × 738 | Sheet 4 · -1.25, +0.5 | Integer | +0.000% | +0.000% | +0.000% |

## Recognizing a burst on arrival

Cross 43 and Rotate 43 accelerate over the same paths as the real
skips in Cross 42 and Rotate 42. Wake incorrectly advances three
phases. Reef rechecks that decision when a mature pace is available.
It keeps the phase if triple speed fits within 0.30 output pixels
and beats the one- and two-loss explanations by more than 0.11.
It retains the earlier decision when its fit cost is at most 0.16.
This last check prevented a real burst on Turn 0 from extending a
one-frame miss to three in development.

On both acceleration clips, Reef removes Wake’s errors at arrivals
25, 26, 27, 29 and 30. Both real-skip outputs remain identical to
Wake and have no wrong phases. On Cross 77 Reef still misses 27 and
28. On Rotate 77 it still misses 27.

Across 2,164 clips, 37 outputs changed, all on accelerations.
Every changed clip lost at least one error and added none. None
increased mean squared image error over the affected arrivals.
Wrong phases after onset fell from **3,485 to 3,426**. Clean clips
rose from 1,113 to 1,135. Clips ending on a wrong phase fell from
237 to 235. The 702 pre-event errors were unchanged.

### Paired projection tests

Each pair keeps camera positions and patches identical. One sequence
loses pictures, while the other accelerates on a regular clock.
Exclude the pair if either method had a wrong phase before the
event on either version. Count an arrival only when the two expected
phases differ. A method must identify both correctly. The arrows
show Wake → Reef, with the first affected arrival counted separately.

| Patches | Pairs kept | First arrival | Arrivals with distinct phases | Both correct |
| --- | ---: | ---: | ---: | ---: |
| Paired | 78 / 96 | 57 → 57 | 533 | 348 → 348 |
| Held | 78 / 96 | 46 → 46 | 533 | 326 → 328 |
| Confirm | 87 / 96 | 53 → 53 | 593 | 376 → 377 |
| Final | 78 / 96 | 56 → 56 | 527 | 352 → 355 |
| Challenge | 78 / 96 | 62 → 62 | 533 | 367 → 376 |
| Drift | 42 / 48 | 29 → 29 | 299 | 191 → 193 |
| Repeat | 42 / 48 | 30 → 30 | 299 | 192 → 193 |
| Cross | 46 / 48 | 28 → 30 | 342 | 204 → 216 |
| Advance | 44 / 48 | 24 → 24 | 312 | 154 → 155 |
| Rotate | 44 / 48 | 30 → 31 | 324 | 211 → 219 |
| Turn | 45 / 54 | 23 → 23 | 268 | 197 → 199 |

Across 662 eligible pairs, correct first decisions rise from 438
to 441. Across 4,563 distinguishable arrivals, the number correct
on both versions rises from 2,918 to 2,959. All 774 real-skip
clips in the paired sets reproduce Wake exactly. The change helps
recognize speed changes. It does not accelerate recovery after a
genuine loss in this suite.

### Including difficult starts

The following counts include every clip. Clean means no wrong phase
from the event onward. Image RMS gives every clip equal weight.
A low average can hide a recovery that fails at the end.

| Test | Clips | Wrong after | Clean clips | Wrong at end | Image RMS ↓ |
| --- | ---: | ---: | ---: | ---: | ---: |
| Established disruptions | 552 | 350 → 350 | 430 → 430 | 12 → 12 | 2.59184 → 2.59184 |
| Tide rapid patterns | 32 | 50 → 50 | 16 → 16 | 2 → 2 | 2.86229 → 2.86229 |
| Swell rapid patterns | 32 | 47 → 47 | 16 → 16 | 4 → 4 | 3.09179 → 3.09179 |
| Paired · skips | 96 | 157 → 157 | 48 → 48 | 10 → 10 | 3.21313 → 3.21313 |
| Paired · acceleration | 96 | 219 → 218 | 33 → 34 | 19 → 19 | 3.44813 → 3.44376 |
| Held · skips | 96 | 208 → 208 | 38 → 38 | 11 → 11 | 3.82920 → 3.82920 |
| Held · acceleration | 96 | 239 → 234 | 29 → 32 | 22 → 22 | 3.73870 → 3.69141 |
| Confirm · skips | 96 | 162 → 162 | 51 → 51 | 9 → 9 | 3.02292 → 3.02292 |
| Confirm · acceleration | 96 | 204 → 202 | 36 → 36 | 21 → 21 | 3.48824 → 3.48484 |
| Final · skips | 96 | 164 → 164 | 47 → 47 | 11 → 11 | 3.37202 → 3.37202 |
| Final · acceleration | 96 | 217 → 213 | 33 → 36 | 22 → 22 | 3.39643 → 3.36776 |
| Challenge · skips | 96 | 115 → 115 | 58 → 58 | 3 → 3 | 3.11277 → 3.11277 |
| Challenge · acceleration | 96 | 241 → 231 | 29 → 34 | 22 → 20 | 3.69103 → 3.61980 |
| Drift · skips | 48 | 75 → 75 | 25 → 25 | 5 → 5 | 3.02893 → 3.02893 |
| Drift · acceleration | 48 | 103 → 100 | 13 → 15 | 11 → 11 | 3.14596 → 3.11974 |
| Repeat · skips | 48 | 72 → 72 | 27 → 27 | 7 → 7 | 2.97026 → 2.97026 |
| Repeat · acceleration | 48 | 108 → 106 | 15 → 16 | 8 → 8 | 3.31361 → 3.30651 |
| Cross · skips | 48 | 81 → 81 | 27 → 27 | 5 → 5 | 3.11242 → 3.11242 |
| Cross · acceleration | 48 | 96 → 81 | 15 → 18 | 1 → 1 | 3.34016 → 3.14522 |
| Advance · skips | 48 | 79 → 79 | 24 → 24 | 4 → 4 | 3.07441 → 3.07441 |
| Advance · acceleration | 48 | 158 → 155 | 12 → 13 | 17 → 17 | 3.73295 → 3.71429 |
| Rotate · skips | 48 | 66 → 66 | 26 → 26 | 2 → 2 | 3.46961 → 3.46961 |
| Rotate · acceleration | 48 | 104 → 94 | 15 → 16 | 3 → 3 | 3.68886 → 3.56834 |
| Turn · skips | 54 | 82 → 82 | 22 → 22 | 2 → 2 | 3.17930 → 3.17930 |
| Turn · acceleration | 54 | 88 → 84 | 28 → 30 | 4 → 4 | 3.50358 → 3.43981 |

Turn uses the remaining 216 patch IDs outside the earlier disruption
sets. These patches can overlap other development work. Each of 18
mosaics has a cluster, a three-picture loss and two separated double
losses, each with a matched acceleration. Turn contributed to the
guard choice, so treat it as a stress test. On the 18 real triple
losses, only one clip stays clean after onset. Both methods miss
35 phases. The 18 matched accelerations have 14 misses each. The
cluster and separated controls account for all four removed misses
on Turn. The first decision is unchanged on all 45 eligible pairs.

## Reproduce

Use Python 3.11+ with NumPy and the complete source export. From the
integration's ZeroSR directory, verify the [measurements](evidence/temporal/recurrent-30/reef.json).
A redraw needs the same bank, worker and toolchain as [Wake](WAKE.md#reproduce)
and fresh output paths. Use software Vulkan for the matching replay.

```sh
python3 temporal_bench/reef_results.py
python3 temporal_bench/wake_results.py --stage-brake "$brake_src" --tools "$ndk/shader-tools/linux-x86_64"
python3 temporal_bench/recurrent_reef.py "$reef_src" --tools "$ndk/shader-tools/linux-x86_64"
export LIVE_REPLAY=0 ZERO_POST_MOTION=0 REPLAY_DRIVER=0
sh "$brake_src/temporal_bench/build_chain.sh" "$cpp" "$brake"
sh "$reef_src/temporal_bench/build_chain.sh" "$cpp" "$reef"
python3 temporal_bench/reef_results.py --replay "$bank" "$worker" "$wake" "$brake" "$reef"
python3 temporal_bench/reef_results.py --stage-taper "$taper_src" --tools "$ndk/shader-tools/linux-x86_64"
sh "$taper_src/temporal_bench/build_chain.sh" "$cpp" "$taper"
python3 temporal_bench/reef_results.py --replay-taper "$bank" "$worker" "$taper"
```

The main redraw checks Brake and Reef on all motion and disruption
sets and Wake on Turn. The 108 small ratio cases and 36 delivery
orders check the actual inputs, phase decisions, output and stored
history against the digests. Their scalar errors come from the stored
measurements. Taper covers ten pans only. Only numbers, digests and
schedules are included. Sintel © Blender Foundation, www.sintel.org,
CC BY 3.0.

## Native qualification

Offline Turnip compilation for Adreno 740 reports 24 registers,
four waves and no private loads or stores in each measured fragment
stage. Phase instructions rise from 4,828 to 4,908. Both full-resolution
stages are unchanged at 4,551 and 4,679. These figures exclude vertex
cost and do not establish frame time.

Native builds use DroidDeck `cc7a51d`, ZeroFG `1e4b887` and NDK
28.2.13676358. Both reproduce their host replay executable, link the
four expected shader modules and pass all 116 route tests each.
Separate DSP builds differ in bytes. Matched packages use the same
16 shared files from the reference, including both DSP architectures.
Between paired trials only the compositor and GPU probe differ. Wake
to Brake changes one vertex header. Brake to Reef changes the phase
and vertex headers.

Keep the trials opt-in. Resolve the remaining contrast and reverse
motion tradeoffs, then check dynamic resizing, late worker replies,
repeated losses, cuts, overlays and frame generation on hardware.
Presentation, thermal behavior, power and rollback still need device
validation. No package was signed or installed.
