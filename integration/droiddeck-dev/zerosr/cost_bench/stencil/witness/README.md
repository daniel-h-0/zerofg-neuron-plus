# Stationary pixels during motion

This private GPU ZeroFG experiment tests a weakness shared with
Neuron+. When a moving sample disagrees between two exposures, the
same screen coordinate can appear unchanged by coincidence. A thin
stationary line can also be real. The distinction matters on camera
pans, crossing objects and screen overlays.

**Keep the ordinary placement rule in the app.** The trial improved the
combined score on original recordings on both drivers. The gain was
small, and isolated controls showed losses on backgrounds seen through
moving gaps. The replay uses the ordinary Auto backend and direct RGBA8
output. It never enables the separate two-color foreground repair.

## Decision

The ordinary final shader favors the color at the same screen position
when the warped samples differ by more than 35 luma codes and the
largest screen-space RGB difference is less than 20/1,000. The
private patch in `neighbors.patch` keeps an explicit hold, an exact match
or any nearby stationary stroke. Otherwise it bypasses this rule only
when all of the following are true.

* The distance between warped donors exceeds six output pixels.
* Each motion error is below one pixel.
* At the center at least one channel changes by more than half a code.
* Each of the four axial neighbors changes by at least nine codes in
  one or more channels.

A clamped border tap sees the matching center, retaining the ordinary
rule there. At most eight extra texel fetches run in this branch. The
change leaves the original flow, weight map, blend, doubt, cleanup and
cut decisions in place. It adds no dispatch, descriptor or persistent
state. The four final SPIR-V variants change. Only the direct RGBA8
route was measured.

## Adreno 740, 27 December

Each of twenty unmodified 720p recordings contributes frames 0 through 8.
Endpoints advance by two, three or four frames. Every intervening frame
is withheld for scoring. That gives four pairs at ×2, two at ×3 and two
at ×4 per clip. History restarts for each multiplier. Results reflect
160 pairs and 280 generated images per driver. The clip prefixes overlap
the longer software screen below.

| Driver | Severe pixels before → after | Severe fixed / added | Isolated change | RGB error change | Temporal change | Improved / worse phases |
|---|---:|---:|---:|---:|---:|---:|
| Qualcomm | 436,696 → 436,141 | 613 / 58 | −307 | −142,449 | −171,813 | 102 / 6 |
| Turnip | 436,695 → 436,140 | 613 / 58 | −307 | −142,349 | −171,714 | 102 / 6 |

Each driver left 172 phases identical. No clip aggregate worsened in
absolute RGB error or severe count. Across both drivers the largest
single 32×32 tile loss was 284 summed RGB codes and the largest
improvement was 516. The change in mean absolute error over the full
set was about −0.000184 codes per channel. Only one output CRC in each
arm matched across drivers. All 280 input and target triples matched,
as did the severe fixed and added counts per phase.

Scoring in `measure.h` uses absolute RGB channel errors, summed over all
pixels. A severe error is at least 64 in any one channel. An isolated
one has no severe neighbor in its 3×3 window. Temporal error sums the
absolute change of signed RGB residuals between consecutive generated
images, across pair boundaries at a fixed multiplier. Each history
restart excludes the first comparison. The other numeric fields cover
squared RGB error, worst tile total and squared differences of the
luma residual across adjacent rows and columns.

| Driver | Factor | Paired samples | Ordinary median | Trial median | Paired median change | Trial p90 | Time left at 60 Hz |
|---|---:|---:|---:|---:|---:|---:|---:|
| Qualcomm | ×2 | 160 | 2.200 | 2.212 | +0.003 | 2.442 | 14.224 |
| Qualcomm | ×3 | 80 | 3.353 | 3.355 | +0.001 | 4.024 | 12.643 |
| Qualcomm | ×4 | 80 | 4.473 | 4.463 | +0.001 | 5.717 | 10.950 |
| Turnip | ×2 | 160 | 1.757 | 1.719 | −0.036 | 1.923 | 14.744 |
| Turnip | ×3 | 80 | 2.715 | 2.703 | −0.009 | 3.143 | 13.524 |
| Turnip | ×4 | 80 | 3.618 | 3.575 | −0.048 | 4.430 | 12.236 |

Times are milliseconds per pair including all requested phases. The
runner in `cases.h` warms both arms, times two rounds in opposite order,
then reruns after deliberately discarding an unsubmitted command buffer.
Within each driver all four rounds reproduced both output CRCs per phase.
The verifier counts each timed pair only once. The pooled median of
paired changes was +0.00255 ms on Qualcomm and −0.03479 ms on Turnip.
On Qualcomm the median was +0.00549 with ordinary first and −0.00023
with trial first. Small deltas can reflect ordering and compiler effects.

P90 uses nearest rank. The final column subtracts trial p90 from
1,000/60. The GPU timestamps in `../kit.cc` bracket the FG commands.
Source rendering, upscaling, uploads, output readback, scheduling and
display costs are excluded. This gives an arithmetic ceiling for the
remaining work. It cannot establish sustained game pacing or scanout.

## CPU Vulkan checks and failures

The software screen used Lavapipe. The same 280 prefixes in the rebuilt
tool matched the two independent arms in the longer run on total absolute
and squared RGB errors, severe and isolated counts, worst tile and
squared luma gradient error. Synchronization validation reported no
error. The original recordings, EV4 comparisons and extra scenes were
used in earlier studies. They are regression checks of varying scope.
Only the two driver records above measure device costs.

| Data | Phases | RGB change | Severe change |
|---|---:|---:|---:|
| All original recordings, ×2/3/4 | 1,786 | −686,619 | −2,752 |
| Four clips, first three pairs per factor | 72 | −46,491 | −177 |
| Sixteen other recordings | 1,415 | −482,361 | −1,916 |
| EV4 town and forest at 720p | 41 | −2,082 | −44 |
| EV4 town and forest at 1080p | 41 | −17,834 | −134 |
| Further 720p scenes with and without overlays | 324 | +2,347 | −92 |
| Further 1080p scenes with and without overlays | 324 | −320,283 | −2,485 |
| Edit and badge controls | 448 | +50,841 | +159 |

The first 72 phases helped select thresholds. The full screen lowered
severe pixels from 2,663,889 to 2,661,137 and isolated ones from 659,022
to 657,397. Of 558 changed phases, 509 improved and 49 worsened on RGB.
The worst loss was 1,113 summed RGB codes and four extra severe pixels
in `c_walk_r1` from frame 20 at ×4 phase 3. Eight clips stayed identical.
Only `acecloud2` had a higher total RGB error, by 13 codes.

Two broader alternatives made the risk clearer. Removing the stationary
override saved 31,465 severe pixels across the 1,786 targets but added
10,136 on the 41 EV4 720p phases, including 3,701 on fixed panels. Scaling
the learned cell confidence by local stationary support and conditioning
the override on weight ≥0.20 saved 22,183 on the recordings but added
16,908 on EV4, including 5,156 on fixed panels.

The measured version preserved severe counts on fixed panels at both
sizes and left the four small Neuron+ comparison windows unchanged. The
216 clean phases from four further scenes improved by 996 severe pixels.
On the same scenes with inserted blinds and slats, gaps alone gained
51 severe pixels at 720p and 138 at 1080p. In the 219-pair editing screen,
the panel and badge error counts held, but overall error increased.
Three cases explain 184 additional severe pixels before offsetting gains
elsewhere. The `diamonds` overlay added 53. The `a1` diamonds and `a5`
slats added 79 and 52 during motion **before** their scene cuts.
These failures remain relevant even though the changed area is small.
EV4 uses retained post-reconstruction endpoint captures. This comparison
does not measure a new SR configuration or continuous post motion.

The private source checkout holds the numeric files and tools.
The review and runtime archives carry this guide only. The numeric
files here contain no images or executables. The report
manifest pins the driver CSVs and `software.csv`. Blank metrics in the
software summary were unavailable. Each chain hashes the ordered source
and result identifiers joined by tabs with a final LF per row.

* Original recordings use clip, gap, start, phase, full source SHA-256,
  ordinary and trial RGB SHA-256.
* EV4 and the additional scenes use the RGBA SHA-256 of A, B, target,
  ordinary output and trial output. Regions within a frame reuse those
  identifiers.
* Editing rows use pair, case, factor, phase and the two RGB FNV-64
  digests. Both submission paths had to agree before counting one row.
  Absolute RGB sums were recovered by rounding the recorded eight-place
  mean times the number of channels.

Subsets overlap. The software summary records the broader search and
its counterexamples. The rebuild below covers the measured 280 phases.

## Reproduction

From this directory, validate the pinned reports and failure controls
without Vulkan or source images.

```bash
python3 -B judge.py
python3 -B test_witness.py
```

Use the ordinary export, patched DroidDeck sources and tools in the
[parent study](../README.md). Set `CAPTURES` to the local comparison
root containing `games` and `footage`. Use new scratch destinations.
The packet builder needs Python 3.11 or newer and NumPy. It checks
the complete source-file hashes, encodes the first nine frames of each
clip losslessly and requires the measured packet digest. The host
decoder separately verifies all 180 reconstructed RGBA hashes and CRCs.
Use the host slot helper for builds and replays on the shared laptop.

```bash
python3 -B rebuild.py "$WORK/plain" "$DD" "$WORK/witness-host"
python3 -B rebuild.py "$WORK/plain" "$DD" "$WORK/witness-arm" \
    --ndk "$ANDROID_SDK_ROOT/ndk/28.2.13676358"
python3 -B pack.py pack "$CAPTURES" \
    ../../../measurements/evidence/temporal/recordings-26.json "$WORK/packet"
python3 -B pack.py check "$WORK/witness-host/replay/fg-720" "$WORK/packet"
export VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json
export LP_NUM_THREADS="${THOR_JOBS:-1}"
(cd "$WORK/packet" && GPU_SMOKE=1 "$WORK/witness-host/replay/fg-720") > "$WORK/prefix.csv"
python3 -B judge.py "$WORK/prefix.csv" --driver host --smoke
```

The host example uses just the first scoring round. Omit both
`GPU_SMOKE=1` and `--smoke` for four rounds. The Android executable
always runs four. The build isolates the two global shader arrays with
external linkage, then checks for exactly one instance of each of eight
distinct final modules in the linked program. The NDK build also checks
the measured ELF digest. These scripts never deploy anything.
