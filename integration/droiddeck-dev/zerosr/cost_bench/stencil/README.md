# Opaque moving graphics in ReallyZero

This offline experiment tests an idea from the [Neuron+ foreground
study](../../../../../bench/resident/adaptive/foreground_study/README.md).
Two strong, recurring colors can identify a moving object that occupies a
small fraction of the screen. This helps some flat graphics applied **after**
reconstruction. The study is separate from the shipping app and both
[ordinary and optional exports](../../app/gpu/LAYER_REPAIR.md).

On 27 December 2026 both Thor drivers improved all nine affected 60 Hz
pairs at each height. These are synthetic moving slats over retained
GPU ZeroSR outputs with an independent screen-fixed panel. They are
offscreen checks. They establish no gameplay, display or power benefit.

## Why it stays in the lab

The same endpoints could describe a late start, an early stop or a smooth
translation. This method assumes smooth translation. For the 720p matched
slats on Qualcomm, 268,369 of 316,085 changed pixels were further from
endpoint A and 270,716 were further from B. These two counts can overlap.
An app that wants protection against instantaneous motion should keep the
existing behavior. Neither a moving graphic nor a held HUD tells the
generator the actual edit time.

The exact ink test also misses reconstructed graphics. A separate replay
drew the slats **before** assisted EV4 on the jittered game frames. All
six sequences received 24 corrections in 24 frames and 17 temporal locks.
Every one of the 54 generated phases stayed byte-identical and 2,345,453
severe bar pixels remained. A post-reconstruction overlay result should
never be counted as a fix for this case.

## Method

* The measured ordinary export uses the explicit timing API revision
  with the default automatic cut policy. The trial changes two shader
  sources and the three corresponding SPIR-V headers in a copy of the
  optional layer tree. This **replaces** that experiment's single-color
  search for this replay. It leaves the camera, scene-cut policy, phase
  scheduling, descriptor shapes and cleanup layout alone.
* [Detection](df_flat.comp) uses 1,024 deterministic probes for two
  neighboring opaque ink runs, with a changing pixel, summed RGB contrast
  of at least 120 and a small hashed histogram. A candidate needs 5–96
  hits. Whole rows at intervals of eight and columns at intervals of 32
  bound the ink in both images. The object must have room on all sides.
  The two bounds must support the same motion within two pixels, with
  displacement at most 16 pixels per axis.
* A second set of 2,048 sites checks both colors, overlap and change.
  An indirect pass runs only for accepted bounds. [Repair](df_paint.comp)
  vetoes an entire 32×32 tile on any shifted palette conflict in its
  16-pixel halo. The two shifted donors must agree exactly, including
  every contributing tap for fractional travel. The current screen
  position must change between endpoints, with ink visible in at least
  one. Cuts are excluded. No reference image or segmentation enters FG.
* The Neuron+ checks for soft edges, repeated rails and midpoint reveals
  have little remaining error on the corresponding GPU samples. At
  the 720p town 15½ 8×8 region, the 1080p town 15½ 32×32 region and
  both 1080p town 18½ rail regions of 8×24 pixels, ordinary Auto had
  one severe error across 1,472 pixels. Compat had two. GPU already uses
  bidirectional dense flow, loop and disagreement checks, learned
  stationary cell weights and sparse cleanup. It also reuses a pair's
  flow across phases. The processor-specific eight-line mask cache and
  quarter-grid thresholds from Neuron+ do not transfer directly.

## Measured GPU time

Every row below covers the nine affected ×2 phases at one height on
Adreno 740. A severe pixel has at least one absolute channel error of
64 or more on 8-bit RGB. Each phase enters the score once. All changed
pixels matched the independently rendered target exactly. No gaps,
reveals or screen-fixed overlays changed.

| Driver | Output | Severe bar pixels before → after | Ordinary median | Trial median | Paired median change | Trial p90 | Time left at 60 Hz |
|---|---|---:|---:|---:|---:|---:|---:|
| Qualcomm | 720p | 223,083 → 51,744 | 2.537 | 2.895 | +0.350 | 3.250 | 13.417 |
| Turnip 1.9.0 | 720p | 223,083 → 51,744 | 2.015 | 2.330 | +0.325 | 2.582 | 14.085 |
| Qualcomm | 1080p | 594,596 → 84,768 | 4.305 | 4.861 | +0.569 | 5.541 | 11.126 |
| Turnip 1.9.0 | 1080p | 594,587 → 84,773 | 3.461 | 3.987 | +0.535 | 4.521 | 12.145 |

Times are milliseconds for the FG command range by GPU timestamps.
Each pair was recorded once to warm both engines, twice with alternating
order for timing, and a fourth time after deliberately discarding an
unsubmitted command buffer. Score the two middle runs. Pairwise medians
can differ from the difference of medians. P90 uses nearest rank. The
last column subtracts trial p90 from 1,000/60. It excludes rendering,
reconstruction, copy and readback, scheduling, display and thermal
effects. It is an arithmetic ceiling on time for everything else.

On six unchanged ×2 clean pairs per height the paired medians were
+0.071 and +0.075 ms on Qualcomm, +0.080 and +0.082 ms on Turnip
(720p then 1080p). Across the broader synthetic ×2/3/4 suite the trial
paid +0.386 and +0.664 ms on active pairs for Qualcomm, +0.374 and
+0.619 ms for Turnip. Even inactive pairs cost +0.090 and +0.106 ms,
+0.088 and +0.099 ms respectively.

## Controls and independent replay

The [scene generator](scenes.h) has 53 pairs and 105 phases per height.
The matched portion has 15 phases including the six clean phases.
A second palette and geometry exercise inclined bars, horizontal and
vertical movement, repeated colors crossing an independent object and
a fixed panel. Those 36 phases improved at both heights. The remaining
54 phases cover clipped edges, low contrast, single-color, soft and
tiny shapes, stationary, disappearing, arriving and recolored objects,
fast or opposing motions, cuts and camera-only movement. Every one
stayed identical. See the [four hash-bound records](evidence/receipt.json)
and the [independent verifier](score.py).

[Software results](evidence/software.csv) on CPU Vulkan use EV4 endpoint
captures shared with the Neuron+ study. On the original 82 ×2 pairs the
existing optional repair was identical to the ordinary output. This
trial improved all 18 pairs with bars. Severe bar pixels fell from
801,551 to 135,397 for Auto and from 866,131 to 137,474 for Compat. On
four further town, forest and mixed camera scenes at ×2, ×3 and ×4,
216 clean phases stayed unchanged. On 432 phases with inserted slats,
severe bar pixels fell from 17,202,748 to 4,764,820. All changes were
confined to the true bars. The summed absolute inter-phase RGB residual
on the 648 phases fell from 25,842,761,466 to 20,110,995,890. These
observations share scenes, endpoints and motion patterns.

A separate software check preserved all 1,786 registered game and
footage targets by RGB digest. In the older 219-pair edit and badge
suite 446 of 448 phases stayed identical. Only a moving checker at ×3
changed. Its panel errors fell from 11,107 and 12,604 pixels to zero.
There were no new severe pixels. Covered edits remain a limitation.

## Filtering after reconstruction

A second private build keeps the same horizontal color separation.
If its histogram misses the 5–96 hit range, it tests **vertical**
neighbors for an exact color run at each end. It retains every later
check. This helps after a filter has rounded the sides of a narrow
bar. It makes no change to the color tolerance.

The 27 December follow-up compared this version against the ordinary
export over 83 pairs and 177 phases per height and driver. The replay
applies each filter independently to A, B and the withheld truth. It
keeps the unfiltered object mask for counting writes outside true bars.
The two middle repetitions give 166 paired timing samples in milliseconds.
Both heights mix ×2 and ×4. The following p90 covers the entire FG command
range per pair, including all requested phases.

| Driver | Output | Active phases | Severe fixed | Median change | Active median change | Clean median change | Trial p90 | Time left at 60 Hz |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| Qualcomm | 720p | 53 | 268,836 | +0.218 | +0.385 | +0.126 | 5.904 | 10.763 |
| Turnip | 720p | 53 | 268,836 | +0.223 | +0.363 | +0.130 | 4.760 | 11.907 |
| Qualcomm | 1080p | 64 | 1,047,394 | +0.297 | +0.610 | +0.137 | 11.402 | 5.265 |
| Turnip | 1080p | 64 | 1,047,398 | +0.303 | +0.585 | +0.135 | 9.297 | 7.370 |

The same timing exclusions apply. Compare changes within each row.
The first trial and this one used different case mixes. The nine
common raw phases did reproduce both earlier output CRCs on the matching
driver at each height. Small cross-driver differences remain in the
filtered counts. There were no changes on the 12 clean or 99 rejection
phases. On every phase that changed, every modified pixel matched the
withheld truth exactly. The other slat pixels can still be wrong.

| Filter | Phases | Severe fixed at 720p | Severe fixed at 1080p, Qualcomm / Turnip |
|---|---:|---:|---:|
| Raw | 9 | 75,918 | 274,096 / 274,096 |
| 2×2 mean, half-pixel shift | 18 | 115,224 | 339,287 / 339,290 |
| 3×3 binomial | 75 | 34,224 | 213,709 / 213,709 |
| Four-neighbor unsharp | 75 | 43,470 | 220,302 / 220,303 |

### Limits on transfer

The extra 720p **software** screen used 22 geometries, three generated
phases and eight filters or codecs. The first version changed 15 of 528
phases, fixing 104,156 severe errors. Vertical support changed 39,
fixing 141,506. Only the half-pixel, binomial and unsharp tests activated.
Both versions missed a ¾-size bilinear round trip, JPEG at q=3, all-intra
4:2:0 AVC at QP 18 and 32, and RGB AVC at QP 18. A further 18 graphics
cases on three recorded backgrounds used these eight conditions plus raw
frames. They include a moving meter, shared colors, transparency,
opposing motion, clipping and a flash. Vertical support changed 64 of
486 phases, fixing 346,965 severe errors with no new severe errors,
worse pixels or stray writes. The 1,786 original unmodified targets and
the 54 pre-EV4 phases remained identical. The EV4 results use retained
endpoints and say nothing about a later continuous motion setting.

A discarded approximate-color version improved some decoded cases. It
changed only three of the 54 pre-EV4 phases, recovering 3,695 out of
2,345,453 severe bar errors. It also failed the event-time control below.
Only the exact vertical version went to the device.

**The same endpoints can give opposite conclusions.** In a separate
host replay a sign crosses the captured approach scene. The replay runs
FG once per filter and scores each result against three event times.
The four filters above give 12 ×4 phases. The sign travels smoothly,
moves immediately after A or waits until B. All three use exactly the
same generated frames, background trajectory and endpoint pixels.

| Motion in the withheld frames | Severe fixed | Severe added | Worse pixels | Writes outside sign |
|---|---:|---:|---:|---:|
| Smooth | 24,375 | 0 | 0 | 0 |
| Immediate | 2,325 | 10,083 | 57,232 | 36,010 |
| At B | 5,751 | 8,035 | 50,898 | 24,347 |

The unobserved event time and the lack of improvement on original
recordings keep this method experimental. The two jump cases also
explain why endpoint agreement alone cannot certify a repair.

The numeric records live under `filtered/`. The report manifest pins
the four original driver CSVs, the host timing counterexample and the
software summary. The summary stores a SHA-256 over ordered rows. Each
row joins A, B, truth and both output digests by tabs with a final LF.
Registered rows instead join clip, gap, start, phase, source digest and
both output digests. The `steady` row is part of `sign`. The `early` and
`late` rows reuse the same pair. The summary preserves the broader sweep,
including the rejected approximation. The reproducible build below
covers the two exact shaders, the device schedules and the timing test.

## Reproduction

From this directory, verify all four checked-in numeric reports without
a device, image files or Vulkan.

```bash
python3 -B score.py
python3 -B test_stencil.py
```

To rebuild, use fresh output paths in an absolute scratch directory
`WORK`, a local `ZEROFG_REPO` with the [pinned objects](../../app/gpu/zerofg.json)
and the patched DroidDeck staging directory `DD` with its loader and
AdrenoTools sources. The measurement used the cc7a51d DroidDeck tree.
On the shared laptop run builds and replays through the host slot helper.
The build uses its `THOR_JOBS` allocation, CMake, C++20, Vulkan headers,
zlib, glslangValidator, spirv-opt and spirv-val. The Android branch
checks both measured final ELF digests with Linux NDK 28.2.13676358.

```bash
python3 -B ../../app/gpu/export_zerofg.py "$ZEROFG_REPO" "$WORK/plain"
python3 -B ../../app/gpu/export_zerofg.py --layer-repair "$ZEROFG_REPO" "$WORK/layer"
python3 -B build.py "$WORK/plain" "$WORK/layer" "$DD" "$WORK/host"
python3 -B build.py "$WORK/plain" "$WORK/layer" "$DD" "$WORK/arm" \
    --ndk "$ANDROID_SDK_ROOT/ndk/28.2.13676358"
```

For a local replay, `PACE` points to the retained pace267 60 Hz comparison
with town and forest, each with `-720`, `-1080` and corresponding `-ev4`
outputs. [Packet recovery](packet.py) verifies the exact sources and
compressed streams. Source pixels and executables stay outside Git.
The command below exercises only Lavapipe. Use a local Vulkan validation
layer when available. The checked build used Khronos validation with
synchronization checking.

```bash
python3 -B packet.py "$PACE" "$WORK/frames"
export VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json
export LP_NUM_THREADS="${THOR_JOBS:-1}"
for h in 720 1080
do
  (cd "$WORK/frames" && "$WORK/host/replay/fg-$h") > "$WORK/host-$h.csv"
  python3 -B score.py "$WORK/host-$h.csv" --driver host --height "$h"
done
```

The arm64 programs are standalone benchmarks using the existing Vulkan
loader. The two binaries at the top of `WORK/arm` are the measured link
order. The scripts here never deploy, load a driver on the Thor or
modify an export. Keep this study out of the renderer, probe and APK.

To repeat the filtered study from the same source trees and frame
packets, use fresh destinations. Set `APPROACH` to the registered 720p
`aceapproach/truth.rgba` file. The host-only timing check verifies this
source before reading frames 2 through 6. It uses the same CPU Vulkan
settings as above.

```bash
python3 -B score.py --filtered
python3 -B test_filtered.py
python3 -B build.py "$WORK/plain" "$WORK/layer" "$DD" "$WORK/filtered-host" --filtered
python3 -B build.py "$WORK/plain" "$WORK/layer" "$DD" "$WORK/filtered-arm" --filtered \
    --ndk "$ANDROID_SDK_ROOT/ndk/28.2.13676358"
for h in 720 1080
do
  (cd "$WORK/frames" && "$WORK/filtered-host/replay/fg-$h") > "$WORK/filtered-$h.csv"
  python3 -B score.py --filtered "$WORK/filtered-$h.csv" --driver host --height "$h"
done
python3 -B filtered/timing.py "$WORK/filtered-host/replay/fg-720" "$APPROACH"
```

## Stationary details on original recordings

The [separate placement study](witness/README.md) compares a change to
the stationary rule on twenty recordings using both drivers. It reports
the gains, losses on moving gaps and extra tests without any two-color
repair.

## Reducing work with unchanged output

The [command recording and shader trials](dispatch/README.md) reuse
the same controls for a smaller descriptor update schedule and five
ways to reduce motion and cleanup work. These trials use the ordinary
export without the two-color detector.

## Repeated edges before reconstruction

The [jittered foreground study](ink/README.md) adds moving foreground
and fixed UI at their respective sample positions before reconstruction.
The repeated-color shader stays in the lab. Changing when motion occurs
between identical inputs can reverse the measured gain. The study also
keeps the rejected stationary-detail variants and both broader identity
checks for the separate dispatch candidate.

## Visibility at the image boundary

The [image boundary study](visible/README.md) transfers the visible-side
question from Neuron+ to GPU motion. It tests five color rules against
known trajectories and recordings and measures both local damage and
temporal error. The most selective rule reduced pooled error but still
lost whole intervals and cost GPU time on both drivers. It stays in the lab.
