# Cove · sharp motion and three lost pictures · 31 December 2026 UTC

[Finch](FINCH.md) follows this trial. It adds a trained detail
correction and revisits all three clips with more wrong phases.

**Keep Cove opt-in.** It recovers a little more of Balanced’s detail on
the primary sharp 1.5× pan in both directions while lowering all four
errors relative to [Reef](REEF.md). It clears both reverse regressions
and reduces wrong phases on genuine triple skips by 21.4%. It still
misreads some accelerations. The stronger cubic blend below is a
separate host experiment with a visible risk of extra texture.

Cove keeps Reef’s network, worker interface, single-frame path and
full-resolution fragment shaders. Only the phase decision and the quad
vertex shader change. GPU denotes the shader route under software
Vulkan. Integer uses on-time host worker results. Neither route measures
phone performance. No shipping settings change.

## Sharp detail in both directions

The input is 1280 × 720 and the output is 1920 × 1080. The camera
steps (+1.25, −0.5) output pixels per arrival or its exact reverse.
The test uses the same 192 validation patches, 20 still arrivals,
12 measured arrivals, four-phase jitter and 20% sharpening throughout.
Image, adjacent, four-arrival cycle and fine errors are RMS in 8-bit
luma units. Contrast measures the fraction of aligned target texture
recovered. One is ideal. Residual is high-frequency error after
fitting that contrast. A lower residual can also mean a softer picture.

| Direction | Route | Method | Image ↓ | Adjacent ↓ | Cycle ↓ | Fine ↓ | Contrast ↑ | Residual ↓ |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Forward | Both | Lab 13 Full | 4.83527 | 4.75549 | 4.79503 | 4.49949 | 0.27108 | 2.51413 |
| Forward | GPU | Balanced | 4.01170 | 3.49398 | 4.46531 | 4.11837 | 0.39026 | 2.68653 |
| Forward | GPU | Reef | 3.71136 | 2.87898 | 2.78010 | 3.87479 | 0.34501 | 1.94187 |
| Forward | GPU | Cove | 3.70521 | 2.87620 | 2.77338 | 3.87205 | 0.34514 | 1.93756 |
| Forward | Integer | Balanced | 3.98495 | 3.47993 | 4.44304 | 4.10418 | 0.40130 | 2.72956 |
| Forward | Integer | Reef | 3.68238 | 2.85755 | 2.75221 | 3.83970 | 0.35506 | 1.96019 |
| Forward | Integer | Cove | 3.67582 | 2.85462 | 2.74493 | 3.83676 | 0.35520 | 1.95564 |
| Reverse | Both | Lab 13 Full | 3.67292 | 3.49971 | 3.08377 | 4.04008 | 0.32735 | 2.11293 |
| Reverse | GPU | Balanced | 3.63807 | 3.59691 | 3.64218 | 3.93640 | 0.39906 | 2.45582 |
| Reverse | GPU | Reef | 3.32033 | 2.80845 | 2.17369 | 3.69488 | 0.37277 | 1.82800 |
| Reverse | GPU | Cove | 3.31723 | 2.80558 | 2.16588 | 3.69222 | 0.37326 | 1.82707 |
| Reverse | Integer | Balanced | 3.61656 | 3.57859 | 3.64217 | 3.92014 | 0.41022 | 2.50032 |
| Reverse | Integer | Reef | 3.29243 | 2.78782 | 2.16773 | 3.65827 | 0.38358 | 1.85067 |
| Reverse | Integer | Cove | 3.28942 | 2.78505 | 2.15956 | 3.65553 | 0.38407 | 1.84953 |

Compared with Reef, aligned contrast rises 0.038–0.039% forward
and 0.127–0.133% in reverse. Balanced still has higher contrast.
The change closes only a small fraction of the gap. Image, adjacent,
cycle and fine errors stay below Lab 13 Full and Balanced on both
routes. Both averaged directions match Reef exactly.

| Sharp set | Route | Image Δ | Adjacent Δ | Cycle Δ | Fine Δ | Contrast Δ |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| 9 pans | GPU | -0.0110% | -0.0063% | -0.0154% | -0.0054% | +0.0020% |
| 9 pans | Integer | -0.0118% | -0.0067% | -0.0169% | -0.0059% | +0.0021% |
| 6 pans | GPU | -0.0422% | -0.0253% | -0.1185% | -0.0192% | +0.0089% |
| 6 pans | Integer | -0.0461% | -0.0269% | -0.1290% | -0.0210% | +0.0091% |

### Reverse controls

Cove uses the speed estimate and the age of the track to decide how
far to move the previous picture. On young tracks the correction
fades out when the larger component falls below 1.16 pixels. Mature
tracks need a stronger estimate. When the transverse step is short,
the shader can move up to 75% toward a nearby half sample. On
shallow, established diagonals it reduces the boost to history
confidence so more of the current projection survives. The existing
checks for texture, scale and consistency still apply. The same
rules run on both signs of motion.

* **Sheet 2 reverse.** Relative to Reef, cycle error falls 0.83–0.84%,
  contrast rises 0.34–0.35% and residual falls 0.55–0.56%. Cycle
  error is now 0.37–0.43% below Wake. All four errors improve.
* **Sheet 5 reverse.** The steeper (−1, +0.75) pan reproduces Wake
  byte for byte on both routes. Relative to Reef, integer adjacent
  error rises 0.0003% and residual rises 0.0018%. Both forward
  controls match Reef.

### Nearby sizes

Deltas are relative to Reef except for the last column, which
compares contrast to Balanced. These are fixed render sizes. They
do not test a change of size in the middle of a pan.

| Input | Direction | Route | Image Δ | Adjacent Δ | Cycle Δ | Fine Δ | Contrast Δ | Contrast gap to Balanced |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1248 × 702 | Forward | GPU | -0.007% | +0.046% | -0.456% | +0.018% | -0.221% | -16.398% |
| 1248 × 702 | Forward | Integer | -0.007% | +0.052% | -0.467% | +0.015% | -0.213% | -16.052% |
| 1248 × 702 | Reverse | GPU | +0.000% | +0.000% | +0.000% | +0.000% | +0.000% | -8.400% |
| 1248 × 702 | Reverse | Integer | +0.000% | +0.000% | +0.000% | +0.000% | +0.000% | -7.948% |
| 1312 × 738 | Forward | GPU | -0.062% | -0.163% | -0.686% | -0.095% | -0.043% | -14.690% |
| 1312 × 738 | Forward | Integer | -0.062% | -0.170% | -0.676% | -0.102% | -0.040% | -14.498% |
| 1312 × 738 | Reverse | GPU | -0.050% | -0.011% | -0.066% | -0.017% | +0.020% | -15.820% |
| 1312 × 738 | Reverse | Integer | -0.055% | -0.011% | -0.090% | -0.019% | +0.023% | -15.700% |

At 1312 × 738 all four errors fall in both directions. Forward
contrast falls slightly. Reverse matches Wake exactly. At 1248 × 702 the reverse is unchanged.
The forward cycle improves at some cost to adjacent error, fine
error and contrast. Keep this case in the acceptance tests.

### More cubic history

Cove + cubic adds 0.22 times the existing difference between cubic and ordinary history samples, weighted by the fast diagonal gate. It changes the two full-resolution fragment modules. It does not enter the native build. These are relative changes from Cove at the primary size.

| Input | Pan | Route | Image Δ | Adjacent Δ | Cycle Δ | Fine Δ | Contrast Δ | Residual Δ |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Sharp | Sheet 4 · +1.25, -0.5 | GPU | -0.200% | -0.073% | +0.049% | -0.113% | +1.002% | +1.121% |
| Sharp | Sheet 4 · +1.25, -0.5 | Integer | -0.184% | -0.056% | +0.098% | -0.094% | +0.982% | +1.168% |
| Sharp | Sheet 4 · -1.25, +0.5 | GPU | -0.476% | -0.131% | +0.205% | -0.233% | +1.115% | +1.085% |
| Sharp | Sheet 4 · -1.25, +0.5 | Integer | -0.480% | -0.126% | +0.211% | -0.232% | +1.119% | +1.111% |
| Averaged | Sheet 4 · +1.25, -0.5 | GPU | -0.159% | -0.037% | +0.104% | -0.070% | +0.484% | +0.500% |
| Averaged | Sheet 4 · +1.25, -0.5 | Integer | -0.144% | -0.032% | +0.135% | -0.062% | +0.468% | +0.531% |
| Averaged | Sheet 4 · -1.25, +0.5 | GPU | -0.263% | -0.064% | +0.205% | -0.116% | +0.721% | +0.778% |
| Averaged | Sheet 4 · -1.25, +0.5 | Integer | -0.245% | -0.056% | +0.240% | -0.109% | +0.703% | +0.795% |
| Sharp | Sheet 2 · +1.25, -0.5 | GPU | -0.018% | -0.019% | -0.104% | -0.004% | +0.467% | +0.659% |
| Sharp | Sheet 2 · +1.25, -0.5 | Integer | +0.000% | -0.002% | -0.128% | -0.003% | +0.471% | +0.640% |
| Sharp | Sheet 2 · -1.25, +0.5 | GPU | -0.198% | -0.046% | +0.102% | -0.076% | +0.706% | +0.845% |
| Sharp | Sheet 2 · -1.25, +0.5 | Integer | -0.120% | -0.020% | +0.187% | -0.034% | +0.619% | +0.846% |
| Sharp | Sheet 5 · +1, -0.75 | GPU | -0.007% | +0.003% | +0.004% | -0.011% | +0.054% | +0.042% |
| Sharp | Sheet 5 · +1, -0.75 | Integer | -0.008% | +0.005% | +0.004% | -0.011% | +0.054% | +0.041% |
| Sharp | Sheet 5 · -1, +0.75 | GPU | -0.028% | +0.044% | +0.054% | -0.044% | +0.243% | +0.227% |
| Sharp | Sheet 5 · -1, +0.75 | Integer | -0.015% | +0.038% | +0.061% | -0.036% | +0.224% | +0.219% |

The primary sharp pans recover more contrast than Cove while still beating Reef on all four errors. Their cycle error rises 0.05–0.21% relative to Cove. The residual rises in both directions. On averaged pans the four-arrival cycle error grows. Inspect surface noise and phase patterns before considering a stronger blend.

## Triple skips

Three missing pictures advance the source by four steps. The arriving
picture has the same jitter as the previous one. Acceleration can give
the same apparent motion with a different jitter. On a clean phase
track Cove uses the stored pace to compare the two luma images at
both predicted displacements. It also checks one and two missing
pictures and a smaller speed change. A young track needs a tighter
motion fit and lower spread. The detector carries the old pace
through a confident recovery. It does not read the delivery schedule.

Each pair keeps the patches and camera positions fixed. One projection
clock jumps by four at the event, the other advances by one. All
counts below include difficult starts. Clean means no wrong phase
from onset to the end. Arrows show Reef → Cove.

| Set | Pairs | Triple skip errors | Clean skip clips | Skip image RMS | Acceleration errors |
| --- | ---: | ---: | ---: | ---: | ---: |
| Turn | 18 | 35 → 22 | 1 → 7 | 3.582 → 3.074 | 14 → 14 |
| Passage | 64 | 135 → 114 | 8 → 17 | 3.398 → 3.149 | 70 → 70 |
| Channel | 64 | 134 → 103 | 11 → 21 | 3.396 → 3.150 | 74 → 76 |
| Total | 146 | 304 → 239 | 20 → 45 | 3.421 → 3.140 | 158 → 160 |

Turn and Passage informed the guard. An earlier version added four
errors on three Passage accelerations. The final revision left those
accelerations intact. Channel was reserved until the revised guard
was fixed. It changes directions, speeds, event ages and mosaics.
Passage and Channel use disjoint mosaics from each other, with
validation tiles reused from older tests. Neither is independent
game footage.

Channel 6 clears six consecutive errors through the end of the
clip. Channel 55 mistakes an acceleration for loss at arrivals
25 and 26. Its matched loss clip is Channel 54. Across all 146
accelerations, the only added errors are those two. Seven genuine
skip clips still end on the wrong phase.

For a stricter test, exclude any pair where either method was wrong
on either clock before onset. Of 125 remaining triple-skip pairs,
both clocks were correct on the **first affected arrival in 14 → 32**
pairs. Across their 1,003 affected arrivals both clocks were correct
698 → 747 times. Most first arrivals remain unresolved.

## Full disruption comparison

Across all 2,420 clips wrong phases after onset fall from **3,839
to 3,728**. Clean clips rise from 1,237 to 1,261. Clips ending on
the wrong phase fall from 246 to 240. Both methods have 776 errors
before onset. Image RMS improves from 3.170 to 3.136. On the
original 2,164 clips the after count falls from 3,426 to 3,365.
Cross 43 and Rotate 43 stay clean. The 24 small pans, eight
intermediate cases, 108 ratio checks and 36 delivery orders match
Reef exactly.

Three clips have a higher after count. Held 30 adds one net error
despite lower image RMS. Advance 59 adds errors at 25 and 27 to an
already troubled acceleration. Channel 55 adds two. On Confirm 118
the count improves but a miss moves to 25. Use the per-arrival
comparison to see these changes. The older Fresh test named
`triple` drops individual pictures across successive arrivals.
It is separate from the 146 paired four-step arrivals above.

Count an arrival in the paired table only if the two clocks expect
different phases. The same clean-start rule applies. Turn here
includes clusters and repeated losses alongside its triple skips.

| Patches | Pairs kept | First arrival | Arrivals with distinct phases | Both correct |
| --- | ---: | ---: | ---: | ---: |
| Paired | 78 / 96 | 57 → 57 | 533 | 348 → 355 |
| Held | 78 / 96 | 46 → 46 | 533 | 328 → 335 |
| Confirm | 87 / 96 | 53 → 53 | 593 | 377 → 380 |
| Final | 78 / 96 | 56 → 56 | 527 | 355 → 360 |
| Challenge | 78 / 96 | 62 → 62 | 533 | 376 → 383 |
| Drift | 42 / 48 | 29 → 29 | 299 | 193 → 193 |
| Repeat | 42 / 48 | 30 → 30 | 299 | 193 → 193 |
| Cross | 46 / 48 | 30 → 30 | 342 | 216 → 220 |
| Advance | 44 / 48 | 24 → 24 | 312 | 155 → 155 |
| Rotate | 44 / 48 | 31 → 31 | 324 | 219 → 229 |
| Turn | 45 / 54 | 23 → 28 | 268 | 199 → 210 |
| Passage | 60 / 64 | 6 → 14 | 510 | 352 → 371 |
| Channel | 50 / 64 | 7 → 12 | 374 | 259 → 278 |

The next table includes all 2,420 clips. Image RMS gives each clip
equal weight. Recovery comparisons cover the integer route.

| Test | Clips | Wrong after | Clean clips | Wrong at end | Image RMS ↓ |
| --- | ---: | ---: | ---: | ---: | ---: |
| Established disruptions | 552 | 350 → 350 | 430 → 430 | 12 → 12 | 2.59184 → 2.59184 |
| Tide rapid patterns | 32 | 50 → 50 | 16 → 16 | 2 → 2 | 2.86229 → 2.86229 |
| Swell rapid patterns | 32 | 47 → 47 | 16 → 16 | 4 → 4 | 3.09179 → 3.09179 |
| Paired · skips | 96 | 157 → 149 | 48 → 48 | 10 → 10 | 3.21313 → 3.17188 |
| Paired · acceleration | 96 | 218 → 218 | 34 → 34 | 19 → 19 | 3.44376 → 3.44376 |
| Held · skips | 96 | 208 → 201 | 38 → 38 | 11 → 11 | 3.82920 → 3.72380 |
| Held · acceleration | 96 | 234 → 234 | 32 → 32 | 22 → 22 | 3.69141 → 3.69141 |
| Confirm · skips | 96 | 162 → 157 | 51 → 51 | 9 → 8 | 3.02292 → 2.96776 |
| Confirm · acceleration | 96 | 202 → 202 | 36 → 36 | 21 → 21 | 3.48484 → 3.48484 |
| Final · skips | 96 | 164 → 158 | 47 → 47 | 11 → 10 | 3.37202 → 3.34405 |
| Final · acceleration | 96 | 213 → 213 | 36 → 36 | 22 → 22 | 3.36776 → 3.36776 |
| Challenge · skips | 96 | 115 → 105 | 58 → 58 | 3 → 2 | 3.11277 → 3.03061 |
| Challenge · acceleration | 96 | 231 → 231 | 34 → 34 | 20 → 20 | 3.61980 → 3.61980 |
| Drift · skips | 48 | 75 → 75 | 25 → 25 | 5 → 5 | 3.02893 → 3.02893 |
| Drift · acceleration | 48 | 100 → 100 | 15 → 15 | 11 → 11 | 3.11974 → 3.11974 |
| Repeat · skips | 48 | 72 → 72 | 27 → 27 | 7 → 7 | 2.97026 → 2.97026 |
| Repeat · acceleration | 48 | 106 → 106 | 16 → 16 | 8 → 8 | 3.30651 → 3.30651 |
| Cross · skips | 48 | 81 → 77 | 27 → 27 | 5 → 4 | 3.11242 → 2.98419 |
| Cross · acceleration | 48 | 81 → 81 | 18 → 18 | 1 → 1 | 3.14522 → 3.14522 |
| Advance · skips | 48 | 79 → 79 | 24 → 24 | 4 → 4 | 3.07441 → 3.07441 |
| Advance · acceleration | 48 | 155 → 157 | 13 → 13 | 17 → 17 | 3.71429 → 3.72971 |
| Rotate · skips | 48 | 66 → 56 | 26 → 26 | 2 → 1 | 3.46961 → 3.40191 |
| Rotate · acceleration | 48 | 94 → 94 | 16 → 16 | 3 → 3 | 3.56834 → 3.56834 |
| Turn · skips | 54 | 82 → 69 | 22 → 28 | 2 → 2 | 3.17930 → 2.99675 |
| Turn · acceleration | 54 | 84 → 84 | 30 → 30 | 4 → 4 | 3.43981 → 3.43981 |
| Passage · skips | 64 | 135 → 114 | 8 → 17 | 0 → 0 | 3.39849 → 3.14860 |
| Passage · acceleration | 64 | 70 → 70 | 43 → 43 | 0 → 0 | 2.83763 → 2.83763 |
| Channel · skips | 64 | 134 → 103 | 11 → 21 | 8 → 7 | 3.39628 → 3.14978 |
| Channel · acceleration | 64 | 74 → 76 | 40 → 39 | 3 → 3 | 2.81506 → 2.82129 |

## Reproduce

From the integration’s ZeroSR directory use Python 3.11+ and NumPy.
The [record](evidence/temporal/recurrent-30/cove.json) contains scores,
schedules and digests. Follow [Reef](REEF.md#reproduce) for the bank,
worker, Reef executable and software Vulkan setup. Use new output paths.

```sh
python3 temporal_bench/cove_results.py
python3 temporal_bench/recurrent_cove.py "$cove_src" --tools "$ndk/shader-tools/linux-x86_64"
export LIVE_REPLAY=0 ZERO_POST_MOTION=0 REPLAY_DRIVER=0
sh "$cove_src/temporal_bench/build_chain.sh" "$cpp" "$cove"
python3 temporal_bench/cove_results.py --replay "$bank" "$worker" "$reef" "$cove"
python3 temporal_bench/cove_results.py --stage-cubic "$cubic_src" --tools "$ndk/shader-tools/linux-x86_64"
sh "$cubic_src/temporal_bench/build_chain.sh" "$cpp" "$cubic"
python3 temporal_bench/cove_results.py --replay-cubic "$bank" "$worker" "$cubic"
```

The main replay redraws Cove throughout and Reef on Passage and
Channel. The 108 small ratio cases and 36 delivery orders check
input hashes, phase decisions, output and stored history. Scalar
errors for those cases are retained from the measurements. The
separate cubic diagnostic covers eight pans. No game assets or
bank are included. Sintel © Blender Foundation, www.sintel.org,
CC BY 3.0.

## Native checks and remaining release work

Offline Turnip compilation for Adreno 740 reports 24 registers,
four waves and no private loads or stores on each measured fragment
stage. The phase stage grows from 4,908 to 5,232 instructions. The
two full-resolution stages remain at 4,551 and 4,679. These counts
exclude vertex cost. The occasional extra luma searches still need
device timing.

The native Cove build uses DroidDeck `cc7a51d`, ZeroFG `1e4b887`
and NDK 28.2.13676358. The embedded replay matched a clean build,
the compositor contained all four expected shader modules and all
116 native route checks passed. The worker binaries differed between
independent builds. The matched Reef and Cove packages use the same
16 reference files including both DSP architectures. Only the
compositor and GPU probe differ. The two changed shader headers
correspond to the phase and quad stages.

Before promotion, check the false detections, contrast and residuals
on independent moving content. Inspect flat surfaces for periodic
patterns or grain. Exercise dynamic resizing, late replies, cuts,
overlays, repeated bursts and frame generation on hardware. Measure
actual presentation, sustained performance and power, and verify
rollback. Nothing was signed or installed.
