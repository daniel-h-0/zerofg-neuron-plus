# Wake · sharp pans and first arrivals · 31 December 2026 UTC

**See [Reef](REEF.md) for the full Brake repeat and native trials.**
The Wake comparison below uses [Surf](SURF.md) as its control.
Wake improves the five
primary measures on the sharp 1.5× pan in both directions. Balanced
still reproduces more of the target texture. Wake removes the extra
misses on Drift 74 and Cross 42, but adds one on the acceleration
version of Cross 42. Keep the release defaults unchanged.

This opt-in trial changes the four-phase motion estimate and how the
vertex shader samples history. The network weights, full-resolution
fragment shaders, worker protocols and single-frame path are unchanged.
GPU means a shader replay under software Vulkan. Integer means on-time
replies from the host worker. These are quality tests.

## Sharp detail at 1.5×

On each run the same 192 validation patches move at (+1.25, −0.5)
output pixels per arrival or the exact reverse. The 12 scored arrivals
follow 20 stationary ones, at 1280 × 720 → 1920 × 1080 with 20%
sharpening. Image, adjacent, four-arrival cycle and fine errors are
RMS in 8-bit luma units. Contrast measures aligned texture as a fraction
of the target. One is ideal. Residual is what remains after fitting
that gain. A smoother picture can have a smaller residual.

| Direction | Route | Method | Image ↓ | Adjacent ↓ | Cycle ↓ | Fine ↓ | Contrast ↑ | Residual ↓ |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Forward | Both | Lab 13 Full | 4.83527 | 4.75549 | 4.79503 | 4.49949 | 0.27108 | 2.51413 |
| Forward | GPU | Balanced | 4.01170 | 3.49398 | 4.46531 | 4.11837 | 0.39026 | 2.68653 |
| Forward | GPU | Surf | 3.72896 | 2.88407 | 2.78812 | 3.88105 | 0.34434 | 1.94839 |
| Forward | GPU | Wake | 3.71806 | 2.88101 | 2.78261 | 3.87741 | 0.34477 | 1.94491 |
| Forward | Integer | Balanced | 3.98495 | 3.47993 | 4.44304 | 4.10418 | 0.40130 | 2.72956 |
| Forward | Integer | Surf | 3.70068 | 2.86319 | 2.75994 | 3.84655 | 0.35424 | 1.96658 |
| Forward | Integer | Wake | 3.68930 | 2.85981 | 2.75420 | 3.84256 | 0.35476 | 1.96322 |
| Reverse | Both | Lab 13 Full | 3.67292 | 3.49971 | 3.08377 | 4.04008 | 0.32735 | 2.11293 |
| Reverse | GPU | Balanced | 3.63807 | 3.59691 | 3.64218 | 3.93640 | 0.39906 | 2.45582 |
| Reverse | GPU | Surf | 3.35661 | 2.81564 | 2.20025 | 3.71332 | 0.36871 | 1.82882 |
| Reverse | GPU | Wake | 3.33311 | 2.81451 | 2.18732 | 3.70210 | 0.37122 | 1.82874 |
| Reverse | Integer | Balanced | 3.61656 | 3.57859 | 3.64217 | 3.92014 | 0.41022 | 2.50032 |
| Reverse | Integer | Surf | 3.32882 | 2.79444 | 2.19352 | 3.67620 | 0.37950 | 1.85047 |
| Reverse | Integer | Wake | 3.30527 | 2.79366 | 2.18064 | 3.66540 | 0.38202 | 1.85111 |

Against Surf on the two routes, aligned contrast rises 0.12–0.15%
forward and 0.66–0.68% in reverse. That recovers about 1% and 8.2%
of the respective remaining gaps, measured as (Wake − Surf) /
(Balanced − Surf). The cycle error falls about 0.20% and 0.59%.
Lab 13 Full trails on all five primary measures.

The forward residual falls 0.17–0.18%. In reverse it rises 0.035%
on the integer route and falls 0.005% on the GPU route. Check smooth
gradients and periodic patterns visually before changing a default.
This diagnostic alone cannot rule out grain or grid artifacts.

### How the history sample changes

As a reliable track matures, blend the filtered velocity toward the
fitted pace on fast diagonals if they disagree moderately. Avoid the
blend when they disagree strongly. Compensate for a short estimate by
up to 2.2% early in the track and 1.5% later, retaining the existing
scale, texture and confidence gates. Neither the direction sign nor
the sheet selects the behavior.

Both extra forward diagonals match Surf. On sheet 2 reverse, adjacent
error rises 0.008% on the integer route and 0.001% on GPU. GPU cycle
error rises 0.030%. On sheet 5 reverse, GPU adjacent and fine error
rise about 0.002% and 0.001% while the integer measures improve
slightly. Keep these separate from the main pan.

Only the fast sharp pan changes among the nine. The original six
and expanded nine retain the same other outputs, as do all averaged
pans including the reverse. All 48 small-pan observations, 16
intermediate-size replays, 36 delivery orders and 216 ratio checks
at nine smaller widths match Surf. Tile spacing limits the correction
on small targets, so repeat the comparison at full output size.

### Full-size checks around 1.5×

The input width moves 32 pixels to either side of 1280. Hold the
output, trajectory, camera jitter in input pixels, target and patches
fixed. Each sharp input pixel samples one texel of the 3840 × 2160
sheet with bilinear interpolation. At 1280 × 720 both signs reproduced
the original input, labels and worker replies byte for byte.

Changes are relative to Surf. The last column compares Wake with
Balanced. A negative gap means the contrast is still low.

| Input | Direction | Route | Image Δ | Adjacent Δ | Cycle Δ | Fine Δ | Contrast Δ | Contrast gap to Balanced |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1248 × 702 | Forward | GPU | +0.000% | +0.000% | +0.000% | +0.000% | +0.000% | -17.343% |
| 1248 × 702 | Forward | Integer | +0.000% | +0.000% | +0.000% | +0.000% | +0.000% | -17.014% |
| 1248 × 702 | Reverse | GPU | +0.000% | +0.000% | +0.000% | +0.000% | +0.000% | -8.400% |
| 1248 × 702 | Reverse | Integer | +0.000% | +0.000% | +0.000% | +0.000% | +0.000% | -7.948% |
| 1312 × 738 | Forward | GPU | +0.152% | +0.139% | +0.258% | +0.081% | -0.174% | -15.466% |
| 1312 × 738 | Forward | Integer | +0.149% | +0.144% | +0.280% | +0.078% | -0.161% | -15.234% |
| 1312 × 738 | Reverse | GPU | +0.000% | +0.000% | +0.000% | +0.000% | +0.000% | -15.820% |
| 1312 × 738 | Reverse | Integer | +0.000% | +0.000% | +0.000% | +0.000% | +0.000% | -15.700% |

At 1248 × 702 both directions reproduce Surf exactly. In reverse,
both methods lose to Balanced on every primary measure. The recovery
state activates twice during the steady pan, and the motion variation
estimate stays below the threshold for the detail adjustment. At
1312 × 738 in reverse the results again match Surf. In the forward
run the early estimate reaches 1.48 pixels horizontally on a 1.25
pixel move. The extra gain pushes it farther from the target. Wake
still beats Balanced on the four errors but loses ground to Surf.

These fixed-size replays do not test a resize in the middle of a pan.

### Brake · a host check on the overshoot

A follow-up on these same six pans changes only the early gain.
As the larger velocity component moves from 1.33 to 1.46 pixels,
the gain moves smoothly from +2.2% to −5.5% before weighting. This is
a test of the diagnosis on known cases. The Android trial uses Wake.

Only 1312 × 738 forward changes. The other ten comparisons match
Wake exactly, including both signs and routes at 1.5×. Relative to
Surf on the changed pan, Brake cuts GPU and integer cycle error by
0.158% and 0.123%, and adjacent error by 0.260% and 0.252%. GPU
contrast rises 0.012%. Integer contrast falls 0.008% and fine error
rises 0.00012%. Brake leaves the 1248 × 702 reverse problem open.
Check other velocities and fresh sheets before considering it for a
native build. It has no skip, device or timing qualification.

## Recognizing a skipped frame on arrival

A sudden displacement could mean a camera speed change or missing
projections. On a steady track with a reliable prior estimate, compare
double and triple speed to the corresponding hypotheses for one and
two lost projections. Use the unshifted phase for a clear speed change.
Change the phase on arrival only when the evidence for loss beats the
speed and normal motion estimates and distinguishes one skip from two.
During recovery, require a tighter triple-speed fit when flow tiles
disagree. No expected labels or future pictures reach the shader.

Within each pair, the two clips follow the same camera positions.
Only the projection clock changes. The first five sets use 32 mosaics
and three pairs per mosaic. Drift, Repeat and Cross each use 24
mosaics and two pairs per mosaic. Advance repeats Drift and Rotate
repeats Cross after freezing Wake. Together the last two add 576
patch IDs disjoint from earlier disruption tests. The repeated
motions and patches come from one collection. Treat them as correlated.

### Getting both versions right

Keep pairs where both methods were correct before the event in both
clips. Score only arrivals with different expected phases. A success
requires the correct phase on **both** clips. First arrival uses the
kept pair count. Both correct includes the first arrival. Arrows
show Surf → Wake.

| Patches | Pairs kept | First arrival | Arrivals with distinct phases | Both correct |
| --- | ---: | ---: | ---: | ---: |
| Paired | 78 / 96 | 55 → 57 | 533 | 343 → 348 |
| Held | 78 / 96 | 40 → 46 | 533 | 306 → 326 |
| Confirm | 87 / 96 | 48 → 53 | 593 | 362 → 376 |
| Final | 78 / 96 | 51 → 56 | 527 | 323 → 352 |
| Challenge | 78 / 96 | 56 → 62 | 533 | 345 → 367 |
| Drift | 42 / 48 | 27 → 29 | 299 | 187 → 191 |
| Repeat | 42 / 48 | 28 → 30 | 299 | 173 → 192 |
| Cross | 46 / 48 | 24 → 28 | 342 | 202 → 204 |
| Advance | 44 / 48 | 23 → 24 | 312 | 151 → 154 |
| Rotate | 44 / 48 | 24 → 30 | 324 | 205 → 211 |

On the first five sets, Wake recognizes 274 of 399 first arrivals
against Surf’s 250. On Drift, Repeat and Cross it recognizes 87 of
130 against 79. Across all eight earlier sets that is 32 gains with
no losses on the first decision. Correct decisions on both versions
rise from 2,241 to 2,356 out of 3,659 distinct-phase arrivals.

On the new Advance and Rotate patches, 88 of 96 pairs had clean
starts. First arrivals rise from 47 to 54, with seven gains and
no losses. Both versions are right on 365 of 636 distinct-phase
arrivals, up from 356. Across all ten sets, 415 of 617 first
arrivals are right against 376. Neither method gets both versions
right in the remaining 202 pairs. Getting the first decision right
does not guarantee correct recovery on later arrivals.

### Including bad starts

Wrong after counts phase errors from the event onward. A clean clip
has none. Wrong at end counts clips still wrong at the last arrival.
RMS weights each clip equally from the event onward. Even on skip
tests the integer worker answers on time.

| Test | Clips | Wrong after | Clean clips | Wrong at end | Image RMS ↓ |
| --- | ---: | ---: | ---: | ---: | ---: |
| Established disruptions | 552 | 358 → 350 | 429 → 430 | 12 → 12 | 2.59653 → 2.59184 |
| Tide rapid patterns | 32 | 50 → 50 | 16 → 16 | 2 → 2 | 2.86229 → 2.86229 |
| Swell rapid patterns | 32 | 47 → 47 | 16 → 16 | 4 → 4 | 3.09179 → 3.09179 |
| Paired · skips | 96 | 157 → 157 | 48 → 48 | 10 → 10 | 3.21313 → 3.21313 |
| Paired · acceleration | 96 | 225 → 219 | 30 → 33 | 19 → 19 | 3.47641 → 3.44813 |
| Held · skips | 96 | 214 → 208 | 38 → 38 | 11 → 11 | 3.83426 → 3.82920 |
| Held · acceleration | 96 | 255 → 239 | 24 → 29 | 23 → 22 | 3.78573 → 3.73870 |
| Confirm · skips | 96 | 167 → 162 | 50 → 51 | 9 → 9 | 3.03869 → 3.02292 |
| Confirm · acceleration | 96 | 213 → 204 | 34 → 36 | 21 → 21 | 3.53169 → 3.48824 |
| Final · skips | 96 | 180 → 164 | 44 → 47 | 12 → 11 | 3.40290 → 3.37202 |
| Final · acceleration | 96 | 239 → 217 | 25 → 33 | 24 → 22 | 3.45814 → 3.39643 |
| Challenge · skips | 96 | 124 → 115 | 56 → 58 | 3 → 3 | 3.13019 → 3.11277 |
| Challenge · acceleration | 96 | 252 → 241 | 25 → 29 | 22 → 22 | 3.74338 → 3.69103 |
| Drift · skips | 48 | 79 → 75 | 25 → 25 | 6 → 5 | 3.05902 → 3.02893 |
| Drift · acceleration | 48 | 108 → 103 | 11 → 13 | 12 → 11 | 3.18076 → 3.14596 |
| Repeat · skips | 48 | 89 → 72 | 27 → 27 | 8 → 7 | 3.01795 → 2.97026 |
| Repeat · acceleration | 48 | 117 → 108 | 11 → 15 | 10 → 8 | 3.36897 → 3.31361 |
| Cross · skips | 48 | 83 → 81 | 25 → 27 | 5 → 5 | 3.13371 → 3.11242 |
| Cross · acceleration | 48 | 102 → 96 | 14 → 15 | 1 → 1 | 3.37129 → 3.34016 |
| Advance · skips | 48 | 82 → 79 | 23 → 24 | 4 → 4 | 3.13354 → 3.07441 |
| Advance · acceleration | 48 | 164 → 158 | 10 → 12 | 18 → 17 | 3.76709 → 3.73295 |
| Rotate · skips | 48 | 67 → 66 | 25 → 26 | 2 → 2 | 3.47858 → 3.46961 |
| Rotate · acceleration | 48 | 116 → 104 | 13 → 15 | 3 → 3 | 3.77414 → 3.68886 |

Across Drift, Repeat and Cross, wrong phases after skips fall from
251 to 228. On acceleration they fall from 327 to 307. Drift 74
keeps the miss at 27 but removes 30 and 31. Cross 42 clears 29.
Its acceleration partner Cross 43 now also misses 30. Drift 26
still misses 24–26. Repeat 51 still misses 25–29. Those are arrival
indices starting at zero.

The 552 established clips improve from 358 to 350 missed phases
after the event, with the same 91 beforehand. The two sets of 32
rapid clips match Surf exactly. The remaining mistakes include
events after a correct first decision.

On the fresh patches, wrong phases after skips fall from 149 to 145
and acceleration errors fall from 280 to 262. The number still wrong
at the end of a skip clip stays at six. Rotate 43 repeats the extra
miss at 30 on Cross 43 despite the different patches. Cross 77 also
adds a miss at 25. Recheck how the phase estimate survives the second
speed change, even when the first decision improves.

## Reproduce

Use Python 3.11+ with NumPy. From the integration's ZeroSR directory,
verify the [observations](evidence/temporal/recurrent-30/wake.json)
and their controls. A redraw requires the bank, matching executables
and shader tools described in [Surf](SURF.md#reproduce) and fresh
output paths.

```sh
python3 temporal_bench/wake_results.py
python3 temporal_bench/recurrent_wake.py "$out" --tools "$ndk/shader-tools/linux-x86_64"
LIVE_REPLAY=0 ZERO_POST_MOTION=0 REPLAY_DRIVER=0 sh "$out/temporal_bench/build_chain.sh" "$cpp" "$wake"
python3 temporal_bench/wake_results.py --replay "$bank" "$worker" "$balanced" "$surf" "$wake"
```

The first redraw covers Wake on the full-size pans and disruptions, Surf
on the new pairs and all three methods at the two neighboring sizes.
Small pans, intermediate sizes, orders and small ratio checks use
stored controls. Only numbers, schedules and digests are included.
Sintel © Blender Foundation, www.sintel.org, CC BY 3.0.

Rebuild and check the separate host control with fresh paths.

```sh
python3 temporal_bench/wake_results.py --stage-brake "$control" --tools "$ndk/shader-tools/linux-x86_64"
LIVE_REPLAY=0 ZERO_POST_MOTION=0 REPLAY_DRIVER=0 sh "$control/temporal_bench/build_chain.sh" "$cpp" "$brake"
python3 temporal_bench/wake_results.py --replay-brake "$bank" "$worker" "$brake"
```

## Native qualification

Offline Turnip compilation targeting Adreno 740 reports 24 registers,
four waves and no private loads or stores for all three fragment stages.
Phase instructions rise from 4,653 to 4,828. Full-resolution stages
stay at 4,551 and 4,679. The counts do not establish frame time.

The native trial uses DroidDeck `cc7a51d`, ZeroFG `1e4b887` and NDK
28.2.13676358. The Android sources reproduced the scored executable.
All four shader digests matched the linked modules. All 116 native
route tests passed. Independent DSP builds differed in bytes. Each
matched pair uses the same 16 shared files, including both DSP
architectures, from the reference. The phase and quad headers change.
Only the trial compositor and its probe differ between paired builds.

Keep the trial opt-in until the contrasting acceleration cases and
remaining detail gap are understood. Check changing render sizes within
one sequence, late and missing worker replies, real rapid drops, cuts,
overlays, frame generation on and off, thermal behavior, presentation,
power and rollback on hardware before promotion. No package was signed
or installed.
