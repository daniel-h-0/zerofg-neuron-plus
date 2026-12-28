# Four-phase reconstruction after the canopy and sky reports

The [R6 history pass](EXTINCTION.md) builds on these results.
It keeps the R3 display on both routes and handles reflections and
disappearing points earlier in the pipeline.

**The R3 display cuts the grid**
on the canopy by 95.5% and fine variation in the sky by 48.6% in the
NPU replay. On the 96 resampled game tests it has lower image error
than Lab 13 Full with jitter on every comparison. The best choice of
input still depends on the source. The same GPU or NPU running with
jitter beats its own centred single-frame result on only 42 of 96
tests. Leave jitter optional.

These numbers describe commit `a499272a` on laptop Vulkan, with every
integer worker result supplied in order. They establish image quality
for that path. GPU cost on Adreno, physical HTP rounding and deadlines
remain open. The gallery (local captures only) retains the
first version (New) and R2 (Revised) alongside R3. The [diagnosis](SURFACES.md)
identifies the original fault and the role of the four projections.

## What changed

On a smooth surface each subpixel position can see a different
brightness, even when the same position repeats faithfully four draws
later. Weighting the nearest positions most strongly prints that
difference onto the output grid. The canopy averages about 168.3,
153.7, 161.2 and 145.4 luma levels at the four positions, with just
0.79 levels RMS change one cycle later. Removing the spatial network
correction still left a grid amplitude of 1.403. Substituting the
old specialist in the new filter gave 1.405.

The new [51-parameter network](../temporal_bench/TRAINING.md#training-the-stationary-placement-model)
chooses how much positional weighting and sharpening to keep on
stable surfaces. It can use a plain four-sample mean on low-detail
surfaces. It was fitted on rendered scenes. The game captures were
inspection and evaluation material. The three additional colour reads
share the existing display pass. In single-frame mode a separate
low-contrast taper reduces noise less aggressively near native size.
The two spatial networks and their worker formats stayed the same.

## Reported pictures

These are 1280 × 720 inputs displayed at 1920 × 1080, with eight
draws per comparison. Both modes start with the same already jittered
pictures. Single uses only the current picture. Lower values below
mean less energy in the indicated band. The imagery has no clean
1080p reference.

| Measurement | Full | New NPU | R2 NPU | R3 NPU | R3 GPU |
|---|---:|---:|---:|---:|---:|
| Canopy grid with history | 0.503 | 1.402 | 0.084 | 0.063 | 0.062 |
| Sky fine variation with history | 0.691 | 1.160 | 0.610 | 0.596 | 0.593 |
| Sky change between draws with history | 1.082 | 2.052 | 1.093 | 1.102 | 1.101 |
| Sky fine variation on single frames | 1.004 | 1.105 | 0.876 | 0.876 | 0.858 |

The first screenshot compared Full **single** with New NPU **jitter**.
On picture five the grid was 0.045 for Full single and 1.441 for New
NPU jitter. R3 NPU jitter gets 0.070. Full single remains a little
smoother there, but its change between draws is 13.84 versus 1.16
for R3 jitter. In the sky screenshot both sides used history.
On picture five, the fine variation fell from 1.216 to 0.618
versus 0.713 on Full. Full still has slightly less frame-to-frame
variation over the clip.

### All 21 original bursts

Use the [same fixed tile masks](SURFACES.md#testing-beyond-those-two-crops)
and pool squared differences before taking a root. Each group has
eight draws per tile. Each triple is **Full / R3 GPU / R3 NPU**, all
with history. Motion and genuine detail can both contribute.

| Input | Quiet tiles | Fine variation | Phase-sensitive tiles | Grid | Change between draws in phase-sensitive tiles |
|---|---:|---:|---:|---:|---:|
| 1280 × 720 | 86,066 | 0.679 / 0.564 / 0.568 | 116 | 0.399 / 0.323 / 0.324 | 1.50 / 1.62 / 1.62 |
| 1136 × 639 | 87,918 | 0.619 / 0.516 / 0.520 | 210 | 0.320 / 0.299 / 0.300 | 1.48 / 1.62 / 1.63 |
| 960 × 540 | 87,031 | 0.552 / 0.427 / 0.428 | 435 | 0.211 / 0.215 / 0.216 | 1.64 / 1.13 / 1.13 |

Full keeps a small grid advantage at 2×. R3 is steadier on those
particular tiles. R2 had 0.281 grid and 1.84 change on NPU at 2×.

### Where Full still looks better

The averages can hide a bad patch. Match the 12 × 12 locations
individually over all eight draws in the [same 21 bursts](CAMERA.md).
These are the percentages of quiet locations where R3 has **less
fine variation** than Full in the same mode. A tie counts for neither
side. Fine variation includes texture, especially near edges.

| Input | Tiles | Single GPU | Single NPU | Jitter GPU | Jitter NPU |
|---|---:|---:|---:|---:|---:|
| 1280 × 720 | 86,066 | 99.0% | 98.3% | 96.3% | 96.1% |
| 1136 × 639 | 87,918 | 94.5% | 92.2% | 95.1% | 94.8% |
| 960 × 540 | 87,031 | 99.1% | 99.0% | 92.0% | 91.9% |

For jitter NPU, 106, 214 and 48 quiet tiles respectively exceeded
Full by more than a quarter luma level RMS. The largest increases
are next to a wing, a second wing and a tailplane. An edge just
outside a quiet tile can affect the reconstruction and high pass
inside it. To check this, also require the **input** to pass the same
selection with two more pixels on every side. Keep the original
output tile. This reduces those counts to 43, 83 and 7 out of
74,415, 76,243 and 74,711.

For a **grid** the difference between those two selections matters
even more. The table counts phase-sensitive locations where R3 has
less energy at the sampling frequency than Full. Both use jitter.
The wider check is a small subset, drawn from 5, 6 and 10 bursts.
The original selection remains the primary comparison.

| Input | All GPU | All NPU | Wider check GPU | Wider check NPU | Wider grid RMS Full / R3 NPU |
|---|---:|---:|---:|---:|---:|
| 1280 × 720 | 74/116 | 75/116 | 13/16 | 13/16 | 0.437 / 0.208 |
| 1136 × 639 | 117/210 | 116/210 | 25/28 | 26/28 | 0.329 / 0.152 |
| 960 × 540 | 219/435 | 222/435 | 45/56 | 46/56 | 0.275 / 0.136 |

On the wider check, the largest increase in **frame-to-frame change**
is on the Ace Combat K1 canopy at all three sizes. At output (948, 744)
with a 1136 × 639 input, Full jitter has 3.429 levels RMS against
6.665 for R3 NPU jitter. On the K2 canopy at (948, 756) with a 960 × 540
input, Full's grid is 0.065 versus 0.309. These are different views
from the initial W1 report. The same surface can appear at several
sizes, and adjacent tiles are correlated. Treat these counts as
descriptions of the recordings, not probabilities for other games.

The [location measurements](evidence/temporal/surface-local-27.json)
use top-left coordinates in the 1080p output. Each pair lists the
R3 route first in its key. RMS values are in baseline then R3 order.
Percentiles use the per-tile RMS difference, R3 minus baseline.
The [reader](../temporal_bench/surface_local.py) checks all 6,048
lossless gallery frames against the archived group totals, including
the original continuous models and the old NPU specialist. Recompute
with `python3 temporal_bench/surface_local.py BURSTS FRAMES` using
the private inputs and frame tree described in that file.

## Checking the cost in detail and light

On 72 frozen render cases per route with 1080p truth, the GPU / NPU
change relative to New was −1.73% / −1.64% image RMS, −1.56% / −1.74%
variation across phases, +0.82 / +0.76 points of contrast aligned
with real detail, and −1.76% / −1.72% unrelated high-frequency
amplitude. On 96 moving render cases with matched NPU replies, R3
changed image / motion error by −0.44% / −0.04%. The largest individual
increases were 0.03% / 0.67%. All are paired means except the maxima.

On the six-size [surface chart](../temporal_bench/surface_chart.py)
the NPU path with history reduces error from phase lighting from
2.021 to 0.283 levels. Independent noise goes from 1.477 to 1.262
versus Full's 1.139. Weak-line gain goes from 0.921 to 0.910
and strong-line gain from 0.936 to 0.963. In single-frame mode
weak-line gain drops from 0.911 to 0.872, still above Full's 0.850.
A smoother sky alone would miss this tradeoff.

The [motion chart](../temporal_bench/README.md#motion-and-light-at-the-phase-frequency)
uses twelve separate cells at four sizes. Values are mean luma RMS
error on a 0–255 scale.

| Target | Full | New NPU | R2 NPU | R3 NPU | R3 GPU |
|---|---:|---:|---:|---:|---:|
| Unwanted phase brightness | 3.241 | 2.423 | 0.287 | 0.216 | 0.216 |
| Same, with noise | 6.830 | 10.157 | 10.064 | 0.901 | 0.901 |
| Faint texture | 0.967 | 0.490 | 0.525 | 0.571 | 0.580 |
| Revealed background | 1.876 | 1.547 | 1.539 | 1.530 | 1.571 |
| Actual four-draw light | 10.196 | 11.487 | 11.273 | 11.288 | 11.288 |
| Looping edge | 5.547 | 6.266 | 6.119 | 6.091 | 6.093 |
| Moving wire | 3.464 | 2.316 | 2.316 | 2.312 | 2.689 |
| Pan from rest | 5.036 | 3.924 | 3.924 | 3.921 | 3.935 |
| Fixed crosshair over motion | 5.883 | 4.600 | 4.600 | 4.556 | 4.594 |

At 2× the first and fifth cells in this table present identical local
input samples for different targets. No local decision can always get
both right. Illumination that almost repeats is also a problem. On a
separate chart with textured borders and correct phase labels, a
3.9-draw light costs 10.504 levels on R3 NPU versus 8.373 on R2 and
8.450 on Full. At 4.1 draws those figures are 10.919 / 7.985 / 7.908.
Retain these tests when changing the repeat criteria.

## Keeping real light changes

**R4 preserves the R3 repair and follows more of a real flash.** On
the 21 original bursts, all three sizes and both routes produced the
same pixels for all 23 draws as R3. This includes all 126 sequences
with history, including the two crops. The single-frame path is
unchanged. The private gallery retains the R3 label.

At half resolution, compare the change in green since the previous
visit to this phase. Look at the four source pixels and the two
corner averages. If they move together within about one code level,
remember the sign for at most two draws. A sudden reversal breaks
the repeat. This leaves a slow ramp alone. The sign uses spare values
in the two-byte motion history only when both affected ages equal
eight. It costs arithmetic, with no extra reads, buffers or passes.

These tests use laptop Vulkan and complete integer replies on the NPU
route. Each number is mean luma RMS error in 8-bit levels across four
sizes. Values in the last two rows also average twelve conditions.
The borders provide independent camera evidence. All runs verified
the correct phase. The first two rates were used to tune the rule.

| Test | Full | R3 GPU | R4 GPU | R3 NPU | R4 NPU |
|---|---:|---:|---:|---:|---:|
| 3.9 draws | 8.450 | 10.504 | 4.028 | 10.504 | 4.028 |
| 4.1 draws | 7.908 | 10.919 | 3.997 | 10.919 | 3.998 |
| Exactly four draws | 9.660 | 10.609 | 10.609 | 10.609 | 10.609 |
| Varied amplitudes, periods and phases | 4.657 | 5.547 | 2.752 | 5.548 | 2.753 |
| Phase bias with noise, with and without drift | 2.850 | 1.456 | 1.456 | 1.457 | 1.457 |

The varied flashes improved in 43 of 48 NPU comparisons. The largest
increase was 0.039 levels or less. The largest increase on a slow or
noisy surface was under 0.003. Exactly synchronous light is still
ambiguous. On a version of the first light chart with no textured
borders, the camera detector itself made 54 wrong choices in 148
votes, up from 15 on R3. Correctly aligned scores omit this failure.
The [subsequent sparse-scene check](PHASE.md#light-without-a-textured-border)
removed all 54 while preserving the scores above. Real shifts with
very little visible texture still caused errors.

All 144 frozen render sequences matched R3 byte for byte. One of 96
moving renders differed with unchanged scores at four decimal places.
Of 192 resampled recordings with history, 20 changed. The largest
relative increase in motion error was 0.007% or less. The largest
improvement was 0.045%. This supports keeping the recommendations
below. The ARM64 build passed the host ABI check. Hardware cost and
response timing remain unmeasured.

Recompute the [paired results](evidence/temporal/lighting-26.json)
from ZeroSR. The reader verifies the R3 report, matched inputs, masks
and worker identities. It rebuilds each ordered set of output hashes
from the shared controls and changed rows.

~~~sh
python3 temporal_bench/lighting_pairs.py measurements/evidence/temporal/lighting-26.json
python3 temporal_bench/lighting_pairs.py measurements/evidence/temporal/lighting-26.json --field change
~~~

The [R5 comparison](HIGHLIGHTS.md) revisits those reflections and
checks the cost on HUD details across the full range of input sizes.

## Resampled recordings

Twelve recordings at eight sizes use a known reference and motion
estimated on that reference. Each cell below compares matched
sampling modes, with equal weight per recording and size. Negative
error changes are better. Counts share content across scales.
The separate [exact-ratio window test](PANEL.md) exercises the
specialist networks with the same display, history and sharpness.

| R3 path and baseline | Image | Motion | Lower image / motion out of 96 |
|---|---:|---:|---:|
| GPU single vs Full | −1.49% | +0.54% | 72 / 43 |
| NPU single vs Full | −1.43% | +0.83% | 73 / 38 |
| NPU single vs Lab 13 NPU | −3.56% | −1.55% | 88 / 58 |
| GPU jitter vs Full | −7.32% | −3.23% | 96 / 51 |
| NPU jitter vs Full | −7.18% | −3.29% | 96 / 54 |
| NPU jitter vs Lab 13 NPU | −7.59% | −3.64% | 96 / 60 |

Switching from centred to jittered inputs on the **same R3 route**
reduced image / motion error on 42 / 29 of 96 tests for each route.
At 640 × 360 to 1280 × 720 the GPU improved 10.18% / 2.53%.
At 853 × 480 the errors rose 6.10% / 15.37%. At 1278 × 718 the
centred version is already close to the target. Its low starting
error makes relative increases especially large. Avoid using a pooled
relative gain to choose a mode across those regimes.

### Recompute

From ZeroSR, run the paired checks on the [stored measurements](evidence/temporal/placement-26.json).

~~~sh
python3 temporal_bench/surface_pairs.py measurements/evidence/temporal/placement-26.json
python3 temporal_bench/panel_pairs.py measurements/evidence/temporal --placement
python3 temporal_bench/panel_pairs.py measurements/evidence/temporal --placement --control common
~~~

The reader checks the earlier report, matched inputs, controls,
workers and motion-chart phase order. Each reported version is bound
to its own executable. Rebuild the filter with the [training instructions](../temporal_bench/TRAINING.md).
