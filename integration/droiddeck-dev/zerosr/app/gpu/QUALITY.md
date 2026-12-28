# ReallyZero camera and scene changes

The default on a detected edit is the second real frame (B) throughout.
A false edit loses an interval of motion. A missed edit can blend unrelated
scenes. These checks affect that decision in the ordinary ReallyZero path.
RC7 and the Neuron+ worker keep their own logic.

The [optional layer repair](LAYER_REPAIR.md) tests independently moving
foregrounds after this decision. Its private rebuild, matched checks,
driver costs and unresolved covered edits are documented separately.

## Choosing the cut time

For a plain ReallyZero pair, call exactly one of these methods before
recording its generated phases. A is the earlier real frame. The host
still presents B at its own time. No scene tag is inferred from jitter,
a cadence gap or a missed presentation.

| Call | Detected cut | Ordinary pair |
|---|---|---|
| `BeginReallyZeroBatch()` | B throughout | Interpolate |
| `BeginReallyZeroNearestBatch()` | A through phase 0.5, then B | Interpolate |
| `BeginReallyZeroCutBatch()` | A throughout | Force the declared cut and hold A |

Use the last call only with producer knowledge that the new scene
takes effect at B. It also disables the optional foreground pass for
that pair. A submitted declaration starts the following solve cold.
An abandoned recording preserves the prior history. In all three
cases call `EndReallyZeroBatch(submitted)` after the submission attempt.
Do not nest batches, mix pairs or use external HUD planes in them.
The choice expires at the end of the batch. Unbatched generation and
DroidDeck's existing adapter retain the default.

Nearest uses the supplied phase, even if its warp uses the midpoint
shader. At ×2, ×3 and ×4 the inferred cut outputs are A, AB and AAB,
respectively. A valid subset keeps its original times. The midpoint
choice matches Neuron+ at an exactly represented half. Neuron+ uses
its own rational schedule. Rounding a timestamp just above 0.5 onto that
grid can change the chosen side. Neither algorithm can recover the
timing of an unobserved event or safely time a status change inside
a continuing scene. The [adapter's phase validation](README.md) runs
before generation and does not declare a cut.

The pinned dense-flow context sets the final pass’s `pc.p.x` to 1
for the default, the raw phase for nearest and 0 for a declaration.
Only the cut branch reads that field. The cut pass’s `pc.b.w` forces
the decision for a declaration. Rebuild the context and its prebuilt
shaders together. Mixing versions can select the wrong endpoint even
when the detector is unchanged.

### Why nearest requires a deliberate choice

A 720p software Vulkan replay made 60 controlled splices from 20 captured
clips and kept a continuous pair on each side. The detector flagged
36 splices (74 intermediate phases) and none of 120 adjacent pairs.
For those 74 phases the same endpoints support opposite histories.
Each score compares generated RGB against captured frames from the
appropriate side of the splice. The uniform model gives equal weight
to each possible change slot from the first generated slot through B.

| Assumed event time | Copy B | Nearest | Hold A |
|---|---:|---:|---:|
| First generated slot | 6.98 | 50.05 | 72.42 |
| Uniform across possible slots | 39.52 | 30.69 | 40.47 |
| At B | 72.32 | 29.95 | 8.82 |

These are conditional mean absolute errors. The timing distribution
of gameplay is unknown. The 53 procedural camera targets per backend
include stops and edits whose hidden frames already show B. In the
earlier paired test, selecting nearest on all detected edits moved
the Auto mean from 12.00 to 24.82 and Compat from 17.59 to 30.01.
Every change was an exact copy of A through the midpoint. Keep the
default unless the caller has evidence for a different policy.

### Default and explicit timing checks

On software Vulkan, both the fast and the optional layer builds
matched all 1,786 generated output hashes from 20 registered 720p
captures with default timing. Each reproduced all 106 paired camera
targets against its preceding export. The two builds also retained the
same differences across the 96 layer-repair targets.

For each build and backend, a separate 88-group clock replay checked
subsets, unequal spacing, the adjacent floats on either side of 0.5,
invalid times, abandoned recording and recovery. It checked the cut word
and compared every accepted phase against the default pixels or the
chosen real frame. On the 60 controlled splices, the two Auto builds
agreed on every decision and output under all three policies. Every
declared interior used A, including on the 24 missed splices.

Separate packed and forced-transfer checks replayed four scenes at
×2, ×3 and ×4 in both backends and both builds. All 1,536 records
including retries matched their corresponding earlier policy controls
for pixels, alpha and copy behavior. These are software Vulkan checks.

### Cut timing on the Thor

A paired check on 27 December 2026 compared the preceding fast export
with the new fast export on Qualcomm and Turnip. The offscreen probe
used Auto, direct RGBA8 at 1280×720 and ×2 to ×4 generation. All 334
default output hashes and error measurements matched on each driver.
This includes 117 copies of B. No app or display timing was measured.

Of 30 phases requesting nearest, the control produced 15 distinct B
copies. Nearest selected A in ten and B in five. The other 15 matched
the control. These counts use exact endpoint matches. The timed phone
run did not read the internal cut word. All 24 declared phases held A
even when the control interpolated. Every phase repeated after a
discard in each of three rounds.

The table gives GPU milliseconds per pair. It uses only the first
submission in each of the last two rounds. Match by pair and round
before computing the median and 90th percentile of changes. The
difference of two medians can differ from the median paired change.

| Driver | Requests | Stamps | Prior median | New median | Median change | p90 change |
|---|---|---:|---:|---:|---:|---:|
| Qualcomm | Default | 324 | 3.9477 | 3.9582 | −0.0015 | +0.0195 |
| Turnip | Default | 324 | 3.0437 | 3.0587 | −0.0018 | +0.0145 |
| Qualcomm | Nearest | 30 | 2.3813 | 2.3891 | +0.0046 | +0.0192 |
| Turnip | Nearest | 30 | 2.0822 | 2.0842 | −0.0022 | +0.0092 |

The default differences are small relative to run variation. Declared
holds substitute a different operation, so their timing cannot establish
an interpolation speedup. The check deliberately forced A on 12
pairs including ordinary motion and early edits. This increased
hidden-frame error on 22 of 24 phases. Supply the declaration only for a known change at B.

## Decision and limits

On a fresh pair the original flow check had no previous correlation to
compare. It always took the conservative branch. We retain that fallback
with two exceptions that require good forward and backward correspondence.
A valid point must land inside the second frame, match luma within 12 of 255
and return to within 0.8 pixels at the cut pyramid level.

* For a broad pan, the existing camera search must beat every nonlocal
  alternative by more than one luma level and more than 1/16 of the winning
  cost. Shifts within two Manhattan steps of the winner can differ by
  rounding. The motion must cover at least 1/16 of picture width by the
  first requested phase, capped at the midpoint. The camera error must be
  below 75% of image contrast. At least one third of samples must confirm
  its direction and size. Correlation after warping must reach 0.5.
* A moving fine pattern can invert correlation even with a zero camera
  shift. Require a low camera error, stable luma distribution, correlation
  after warping of at least 0.55, and at least 60% of samples confirming a
  small nonzero motion close to that of the center. A quiet rotation alone
  is insufficient.

Matching dark top and bottom bands can hide even an obvious splice.
Check shared bars at both edges. Require a luma distribution change,
poor camera match, weak lit correlation and very little valid motion away
from the border. At least one quarter of total absolute luma change must
go in each direction. This protects against brightness ramps on turns.
On a continuing sequence require a drop in correlation as well. Side-only
bars can pin the camera estimate to the wrong axis on a rapid turn, so
they keep the original policy.

The camera search writes 625 scores only on a fresh picture with enough
existing cleanup-list space. Each cut lane checks at most one of them.
A small image without that capacity cannot use the pan exception. The
first eleven tile flags hold reduction results until the decision clears
them. Even 64×64 has sixteen flags. Correlation history after both lists
stays separate. There is no new buffer, dispatch or readback in the
production path. Additional samples and more frequent interpolation still
cost time.

Two endpoints cannot tell when a turn stopped. The displacement check kept
the measured 82-pixel stop safe. A larger instantaneous move can still be
indistinguishable from a sustained pan. A uniform change in brightness can
also resemble a change of scene. Some predominantly darker cuts are still
missed. A replay on software Vulkan cannot establish handset timing,
presentation or gameplay quality.

## Reproduce on Linux

Use the [Linux probe build](README.md#linux-verification), a Vulkan
validation layer and NumPy. Run the synchronization check separately
because the quality fixture inserts readback barriers. The default
quality reference is the second real image. For the paired test, supply a
trusted probe build using the preceding engine and the same upstream
fixture. Use separate, freshly configured build and export directories.
Use `--expect-identical` when comparing this policy extension against
its immediate predecessor. Omit it for the historical camera comparison
that requires actual improvements. Use `--layer-repair` to verify an
optional candidate against its matching earlier layer build.

~~~sh
python3 host_check.py --grid15 --engines "$ZEROFG_REPO" build
python3 quality_check.py build --baseline "$PREVIOUS_BUILD" --expect-identical --report quality.csv
~~~

The fixture uses the pinned device and allocation code with procedural
1280×720 RGBA8 inputs. No game files are needed. It logs the camera shift
and cost, competing shift flag, forward and reverse agreement, support,
correlations, brightness changes, decision, exact copies of A and B and
the RGB output digest. All counters come from the actual Vulkan reduction.
An independent checker verifies the final pixels. The light pulse peaks
at a single real frame. Its return continues the preceding pair.
The report scores the default. The fixture separately checks the two
explicit batch choices, including a switch on an otherwise continuous
pair and the floating-point neighbours of 0.5. The batch synchronization
test abandons both policy choices before recording ordinary phases.

RGB mean absolute error (MAE) is on a 0–255 scale. A severe pixel misses
any channel by at least 64 levels. Count newly severe and corrected pixels
separately. An isolated severe pixel has no other severe pixel in its 3×3
neighborhood. A broad error can shrink and leave isolated points.
The report distinguishes newly severe isolated pixels from points that
were already bad. It also tracks formerly clean 3×3 neighborhoods that
gain an isolated error and the reverse direction.

The worst tile records the largest increase in MAE over 32×32 tiles,
including partial edge tiles at their actual area. Edge error uses target
gradients of at least 40 levels. A moving edge also requires an endpoint
change of 12 levels. The worst moving boundary uses only tiles with
at least 32 such pixels. Edits are policy checks against B.
The two periodic directions share identical endpoints and deliberately
have different midpoint targets.

### Synthetic comparison

Both arms used direct RGBA8, five contexts and the same source fixture.
The preceding pin included the synchronization and submission fixes.
The comparison includes the ambiguous and policy targets described above.

| Backend | Output times | Improved | Unchanged | Worse | Mean MAE | Severe corrected | Newly severe | Isolated |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Auto | 53 | 14 | 39 | 0 | 20.287 → 12.000 | 5,136,135 | 279,922 | 74,972 → 63,655 |
| Compat | 53 | 6 | 47 | 0 | 21.312 → 17.587 | 1,751,792 | 55,460 | 80,330 → 80,201 |

Auto recovered the six fast-pan phases, the five ×3 and ×4 slat phases,
and three letterboxed edits. Compat cleared fewer cut decisions because
its flow did not confirm the wide pan. The largest local MAE increases
were 27.08 and 25.83 respectively. The held checkerboard, central slats,
covered edits, stops, tied shifts, exposure controls, flash and unchanged
picture retained previous output. The flash still has visible residual
error. The three darker edits, plus both edits with only side bars, were
left unchanged. The isolated count includes the policy targets. It can
rise on individual phases, particularly the ×4 slats, even when the total
number of severe errors falls.

## Independent starts

The larger offline replay used recorded turns and procedural layers. Every
control RGB digest matched the preceding replay. Both arms ran unmodified
on software Vulkan and started from empty history for each pair.

* On 742 hidden targets, 26 improved and 716 stayed exact. Mean MAE fell
  from 14.928 to 14.182. Of the original 96 pan targets, nine improved.
  Six of the other 120 turn targets improved. All six targets in the
  82-pixel stop retained B.
* On the 26 changed targets, 5,661,947 severe pixels were corrected and
  234,552 appeared. Isolated counts fell from 64,986 to 32,184. The
  worst local tile increased by 72.22 levels despite a lower frame error.
* Of 229 edit policy targets, B copies rose from 115 to 127. No earlier
  success was lost. All 15 covered edits and 54 of 56 unpadded splices
  kept B. The padded splice result rose from 10 to 22 of 98. All 272
  padded uninterrupted targets and ten controls without hidden truth
  retained their pixels.
* An extra 972 output times applied gain and offset ramps to moving
  inputs. One improved and the others stayed exact. Simpler border rules
  damaged those ramps. The final guard also missed many darker edits.

## RC7 on the Thor

DroidDeck uses ReallyZero. The retained RC7 API also runs on the Thor.
On 2026-12-27 Qualcomm's compiler crashed during `vkCreateComputePipelines`
for RC7's first `kJump` shader on Adreno 740 (vendor `0x5143`, device
`0x43050a01`, driver `0x802a4035`). The interim guard returned
`kUnsupported` before compilation in Auto and Compat. Turnip 1.9.0 kept
all eight RC7 hashes and both drivers kept all 272 ReallyZero outputs.
The corrected shader pair below replaces the guard. Never replay the
original pair on the affected driver.

### The corrected pair

`kSeed` already finds the first plane attaining the minimum cost. It saves
that index in `P_RAW` during the full seed pass. All six possible indices
fit exactly in a float. The index stays valid through three jump passes
and a barrier before `kRaw` writes the matte over it. This adds
no buffer or dispatch. Each jump visits the original eight neighbours
in order, uses a strict comparison for ties and masks out-of-bounds
candidates. The last pass uses the saved winner for the existing
correction rule. This removes a second cost search. Unrolling the jumps
alone still crashed the compiler. The precise compiler fault is unknown.

A software Vulkan replay forced all label solves on 18 pairs per backend
at 1280 × 720. The corrected pair matched all 2,073,600 label words and
all 68 RGB hashes from the earlier algorithm. As a sensitivity check,
disabling just the last correction changed 22,375 labels and 24 outputs
on Auto, and 16,012 labels and 19 outputs on Compat.

A clean arm64 build then ran on both Thor drivers with Auto and Compat.
For each combination the shell replay exercised 34 generated phases
at ×2, ×3 and ×4 on each of the three output requests. All 408 outputs
passed schedule, alpha and transfer checks. RC7 uses a blit for either
RGBA8 request and writes packed output directly. The eight original
Turnip ×2 controls retained their hashes and error counts. The original
Qualcomm shader could not produce a comparison. All 816 ReallyZero
outputs matched the earlier camera revision, including the retries
after discarding work. These are offscreen checks of the linked engine.

## Handheld check

On the AYN Thor, the Qualcomm driver and Turnip each ran three rounds of
the same shell-only 720p replay. It used the linked engine, without a
surface or real app content. A pair was first recorded normally and then
retried after abandoning one or more command buffers. It also included
three consecutive ×4 pairs. The rerendered pixels, fill counts and blits
matched for all six backend and output combinations on both drivers.

The following counts use the 30 unique known-motion targets on each
driver. The three edit targets and one ambiguous direction are excluded.
RGBA8 storage output, RGBA8 via blit and packed 10-bit output produced the
same improvement counts. The table shows direct RGBA8. All three edits
showed B after the change, compared with two before.

| Driver | Backend | Improved | Unchanged | Worse | MAE | Severe pixels | Isolated pixels |
|---|---|---:|---:|---:|---:|---:|---:|
| Qualcomm | Auto | 11 | 19 | 0 | 18.989 → 7.214 | 5,557,453 → 1,203,202 | 34,949 → 27,052 |
| Turnip | Auto | 11 | 19 | 0 | 18.989 → 7.215 | 5,557,454 → 1,203,249 | 34,948 → 27,048 |
| Qualcomm | Compat | 3 | 27 | 0 | 18.620 → 14.914 | 5,625,088 → 4,449,492 | 33,704 → 36,775 |
| Turnip | Compat | 3 | 27 | 0 | 18.620 → 14.914 | 5,625,086 → 4,449,490 | 33,704 → 36,775 |

Compat's ×4 slats are the important exception to the aggregate isolated
improvement. They lost over one million severe pixels but gained 3,071
isolated ones on each driver.

### GPU cost

GPU timestamps bracketed the entire batch of generated phases. Exclude
upload, readback, presentation, discarded recordings and the diagnostic
trace. The table reports the median paired change on Auto with direct
RGBA8. Positive values took longer. The ×2 change is one distinct fixture
repeated three times. Each ×3 and ×4 change uses two fixtures.

| Decision | Batches | Qualcomm ms | Turnip ms |
|---|---:|---:|---:|
| Interpolated in both | 24 | +0.006 | +0.010 |
| Copied B in both, excluding steady | 9 | −0.0004 | +0.010 |
| New interpolation ×2 | 3 | +1.38 | +1.00 |
| New interpolation ×3 | 6 | +3.03 | +2.15 |
| New interpolation ×4 | 6 | +5.28 | +3.79 |
| New edit | 3 | −2.99 | −2.05 |

The cost of generating frames that previously copied an endpoint is
substantial. These offscreen samples do not measure scanout or sustained
game cadence.

## Cost of the final pass

The motion guide keeps the original filtered center. The HUD check and
in-place blend share two separate unfiltered endpoint texels. Intermediate
phases also reuse both motion vectors. Both output formats use three
component gathers at the center of the two-by-two footprint to limit the
sharpening filter. The sampler clamps at each edge. The range reduction is
independent of gather component order. The five filtered taps and
Catmull-Rom weights stay the same.

An earlier trial shared the unfiltered texels with the guide as well.
All 1,786 recorded software Vulkan targets and the 720p handset fixtures
matched the control. A cropped 10-bit fixture changed one pixel. At
1080p on hardware the two endpoint pairs matched exactly, but six
generated images per driver changed. Of 12,441,600 generated pixels,
460 changed by more than one level on Qualcomm and 490 on Turnip.
Maximum channel changes reached 38 and 33. That version was rejected.

The corrected shaders matched all 1,786 recorded RGB hashes across
20 clips and the 32 software Vulkan output files, including packed crop.
The following Thor comparison used matching RGSS4 sources at 1280×720,
upscaled to 1920×1080 with direct RGBA8 Auto generation. All 16 sampled
outputs and their real endpoints matched exactly across the control,
gather-only and corrected variants. Each run measured 96 source groups.
Times are median GPU milliseconds. The control already had the camera,
cut and RC7 changes. Every run used the same upscaler with the private
pipeline cache off.

| Driver | Factor | FG control | FG gathers | FG corrected | Upscale + FG control | Upscale + FG corrected |
|---|---:|---:|---:|---:|---:|---:|
| Qualcomm | ×2 | 3.903 | 3.843 | 3.692 | 12.388 | 12.159 |
| Qualcomm | ×4 | 10.126 | 9.918 | 9.455 | 18.581 | 17.925 |
| Turnip | ×2 | 3.198 | 3.179 | 3.096 | 6.812 | 6.713 |
| Turnip | ×4 | 8.165 | 8.133 | 7.745 | 11.772 | 11.352 |

A group generates one phase at ×2 and three at ×4. GPU times exclude
source upload, readback and presentation. The packed path has separate
correctness checks. The direct measurement does not establish a speedup
there. These short offscreen runs cannot establish game cadence.

## Sustained cost with GPU ZeroSR

The Thor's Adreno 740 replayed a 24-picture loop under two conditions,
centered samples and labelled RGSS4 jitter. Each cell below gives **centered /
jittered** results in that order. The GPU total covers Grid Any SR and
ReallyZero Auto direct RGBA8, including preparation and all generated
phases. FG isolates the generation portion of that time. Both exclude
upload. Fence p99 measures from the scheduled arrival of the second
real frame B to the host's observation of the entire group's completion.
It includes upload, CPU recording and wake-up delay. All times are ms.

An input of 848×480 went to 720p and 1280×720 to 1080p. Each run began
with 32 warm-up groups and measured 121 seconds at 120/m source Hz.
Factor m was ×2, ×3 or ×4, giving 7,260, 4,840 or 3,630 measured
groups per run. Each group had one new source and m−1 generated phases.
The harness observed the planner, then explicitly requested all phases.
No measured group received a shorter recommendation.

The last two columns count fences later than **B + 1** and **B + m**
ticks of the nominal 120 Hz timeline. The first tests the first phase
after one source period of buffering. The second allows a full source
period after B arrives. Neither driver exposed a usable clock calibration
for individual phases. A phase may have finished earlier than the group
fence. These are offscreen observations without game or display work.

| Output | Driver | GPU p50 | FG p50 | Fence p99 | Late at 1 tick | Late at m ticks |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| 720p ×2 | Qualcomm | 4.74 / 6.29 | 2.31 / 2.32 | 7.23 / 10.53 | 10 / 4323 | 0 / 0 |
| 720p ×2 | Turnip | 2.70 / 3.61 | 1.84 / 1.83 | 4.62 / 6.36 | 0 / 0 | 0 / 0 |
| 720p ×3 | Qualcomm | 5.96 / 7.46 | 3.53 / 3.52 | 10.36 / 13.13 | 227 / 4840 | 0 / 0 |
| 720p ×3 | Turnip | 3.66 / 4.55 | 2.80 / 2.77 | 6.69 / 8.46 | 0 / 54 | 0 / 0 |
| 720p ×4 | Qualcomm | 7.29 / 8.78 | 4.85 / 4.83 | 13.25 / 16.30 | 3252 / 3630 | 0 / 0 |
| 720p ×4 | Turnip | 4.77 / 5.65 | 3.90 / 3.87 | 8.80 / 10.47 | 151 / 175 | 0 / 0 |
| 1080p ×2 | Qualcomm | 9.22 / 12.30 | 3.76 / 3.71 | 13.48 / 17.70 | 7260 / 7260 | 0 / 312 |
| 1080p ×2 | Turnip | 5.05 / 6.82 | 3.15 / 3.10 | 8.23 / 10.26 | 54 / 511 | 0 / 0 |
| 1080p ×3 | Qualcomm | 12.07 / 15.08 | 6.60 / 6.50 | 20.61 / 24.76 | 4840 / 4840 | 0 / 24 |
| 1080p ×3 | Turnip | 7.29 / 9.02 | 5.39 / 5.30 | 13.11 / 15.34 | 2260 / 4840 | 0 / 0 |
| 1080p ×4 | Qualcomm | 15.05 / 18.04 | 9.58 / 9.46 | 27.58 / 31.57 | 3630 / 3630 | 0 / 0 |
| 1080p ×4 | Turnip | 9.76 / 11.47 | 7.86 / 7.75 | 17.97 / 20.64 | 3630 / 3630 | 0 / 0 |

The table uses the Qualcomm and Turnip 1.9.0 launches with the private
pipeline cache disabled. On matching group positions, the median added
upscaling cost of jitter assistance ranged from 1.51 to 1.54 ms at
720p on Qualcomm and 0.91 to 0.92 ms on Turnip. At 1080p the ranges
were 3.121 to 3.125 ms and 1.818 to 1.822 ms respectively. The small
differences between factors and cache settings have one run per setting.

Separate Turnip runs reused a cache populated by a short prime on each
route. Including those runs, each input mode produced 166,980 generated
pictures from 94,380 groups. At one tick the centered runs had 31,089
late fences and the jittered runs had 47,037. At m ticks only jittered
1080p Qualcomm had misses. Of its 336 misses, 326 fell on the artificial
join between pictures 23 and 0. No two such misses were consecutive.
At 1080p ×3 and ×4 even Turnip missed every one-tick deadline with
jitter enabled. A low average cost alone cannot establish delivery.

The largest whole-device mean USB input was 5.26 W on jittered 1080p ×2
Qualcomm. Samples showed 615 MHz GPU frequency, 80% battery charge and
zero battery current. The hottest observed GPU zone reached 56.3 °C.
USB readings include the screen, observer and system. The two modes
were run at different times, with up to 2.15 W change in mean input
between the first and last complete 15-second windows of one centered
run. These values cannot isolate the incremental power of jitter or FG.

These measurements use the ordinary solver after the filtered guide
fix, before the two jitter verification optimizations. In a separate
1080p ×2 test of 2,160 jittered groups per driver, the 32-bit window
mask lowered median Qualcomm SR recording at three predicted CPU peaks
from 4.11 to 1.18 ms. Qualcomm group misses changed from 94 to 91,
including the same 90 loop joins. Turnip stayed at zero. The shorter
repeat checks the CPU change only. The optional layer measurements in
[LAYER_REPAIR.md](LAYER_REPAIR.md) use an independent harness.
