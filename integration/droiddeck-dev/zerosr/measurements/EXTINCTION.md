# ZeroSR R6 · reflections, disappearing lights and small text

R6 keeps the canopy and sky repair and shortens the trail from a light
that goes out. It recovers most of the thin-stroke accuracy lost by
[R5](HIGHLIGHTS.md). This revision changes the
[half-resolution history pass](../compositor/jsr_acc_half.frag).
The spatial networks and the single-frame path are unchanged.
Use GPU single at 0% extra sharpening for a changing input size.
For a steady size, consider NPU single if the extra frame is affordable
and corrections arrive on time. Keep four-phase history opt-in.

These are laptop Vulkan replays. NPU means an aligned integer reference
reply on every draw. The test says nothing about HTP deadlines,
compositor cost on Adreno or handheld battery life. The
private gallery (local captures only) keeps the first version,
R3, R5 and R6 available side by side.

## The reported crops

The canopy screenshot had Lab 13 Full single on the left. The sky
screenshot used Full with history. Both right sides used the first NPU
history replay. All the original pictures already contain camera jitter.
The table uses history on both sides and averages the eight source frames.
Change uses seven differences. Results are RMS levels on a 0–255 scale.
See [the masks and definitions](PLACEMENT.md#reported-pictures).

| Original crop, 1280 × 720 to 1920 × 1080 | Lab 13 Full | First NPU | R3 NPU | R5 NPU | R6 NPU | R6 GPU |
|---|---:|---:|---:|---:|---:|---:|
| W1 canopy grid | 0.503 | 1.402 | 0.063 | 0.063 | 0.063 | 0.062 |
| J P1 sky fine variation | 0.691 | 1.160 | 0.596 | 0.597 | 0.595 | 0.592 |
| J P1 sky change | 1.082 | 2.052 | 1.102 | 1.113 | 1.105 | 1.104 |
| I K1 reflection change | 0.894 | 0.741 | 4.472 | 0.552 | 0.552 | 0.602 |

The single-frame Full canopy measured 0.093 grid and 13.839 change.
The R3 single-frame NPU still has more grid there at 0.116. On the
sky the single-frame NPU went from 1.105 to 0.876 fine variation,
versus 1.004 for Full. Lower variation can also mean lost texture.
There is no native 1080p truth for these recordings.

In the second reflection comparison, I K1 at 1136 × 639, R6 NPU
changes by 0.293 levels, down from 6.665 on R3. In I K2, step from
the sixth to seventh picture. The bright point loses intensity.
R5 NPU still peaks at 216.25 in the small corner of the crop.
R6 falls to 203.25. The 12 × 12 interior still has 1.078 levels
of fine variation against Full's 0.681. The change alone cannot
tell us whether a light should remain visible.

The same masks cover 21 recordings per size. The grid columns use
all phase-sensitive tiles. The quiet columns use the subset with a
quiet surround. The last column counts quiet tiles on which R6 NPU
exceeds Full by more than 0.1 level. The inputs are centre crops.
Changing the scale also changes the visible field.

| Input | Grid Full | Grid R6 GPU | Grid R6 NPU | Quiet Full | Quiet R6 NPU | Higher by >0.1 |
|---|---:|---:|---:|---:|---:|---:|
| 1280 × 720 | 0.399 | 0.320 | 0.321 | 0.612 | 0.506 | 275 / 74,415 |
| 1136 × 639 | 0.320 | 0.296 | 0.297 | 0.567 | 0.466 | 284 / 76,243 |
| 960 × 540 | 0.211 | 0.212 | 0.214 | 0.512 | 0.387 | 121 / 74,711 |

Full retains a small 2× grid advantage across all 435 phase-sensitive
tiles. With a quiet surround, grid at 2× falls to 0.118 on R6 NPU
against 0.275 for Full in 56 tiles. At 1.5× and 1.69× the R6 NPU
change on all phase-sensitive tiles still exceeds Full by 0.014 and
0.048 levels respectively. Keep those distinctions when comparing
screenshots and motion.

## What changed

The four green samples at half resolution can resemble a shifting
edge when a reflection changes with the projection. R5 subtracted
the expected change on a local ramp and tested repeatability. R6
narrows the test using both contrast and the size of the change.
This helps preserve a thin stroke beside a high-contrast edge.

A second check asks whether a previously high-contrast area is now
flat. Compare the current 2 × 2 footprint with the previous draw
and with the previous visit to this phase. Require a change since
that visit. A steady point can disappear at a single camera offset
and return on its own. Reduce the effective history count only
when estimated motion is small. A fast edge leaves an empty patch
on every draw. All three signals were available in the same pass.

## Lights with known timing

[The chart](../temporal_bench/point_chart.py) places 180 positive and
negative spots per frame on a textured registration target. It uses
six layouts, four input sizes, a 768 × 432 output, 40 draws and
three spot widths. Each combination includes fixed points, slow drift,
travel and two off/on events. The centred inputs have no jitter.
The four-phase inputs have the recorded subpixel offsets. Compare
with both point samples and the integral over an output pixel.
The last three seeds test fresh positions and noise after exploration.
The experiment models light changes, not a complete game renderer.

The first three columns average RMS error by layout, size, motion
and width. Change uses the difference of errors between consecutive
frames. For the blinking spots only, off is the remaining peak in the
original polarity. On is the signed error at the first returning peak.
Negative values mean a dimmer returning light or a weaker dark point.

| Route | Point | Integrated | Change | First off | Second off | Third off | First on |
|---|---:|---:|---:|---:|---:|---:|---:|
| Full single | 1.824 | 1.540 | 1.499 | 1.85 | 1.84 | 1.83 | −16.45 |
| GPU single | 1.697 | 1.421 | 1.401 | 1.74 | 1.73 | 1.72 | −17.36 |
| NPU single | 1.751 | 1.487 | 1.431 | 1.78 | 1.76 | 1.76 | −17.36 |
| Full jitter | 2.698 | 2.405 | 1.824 | 22.43 | 19.33 | 16.25 | −31.00 |
| R5 NPU jitter | 2.133 | 1.847 | 1.774 | 24.40 | 16.99 | 9.61 | −34.06 |
| R6 GPU jitter | 1.968 | 1.680 | 1.654 | 8.43 | 5.52 | 2.89 | −24.84 |
| R6 NPU jitter | 1.971 | 1.684 | 1.656 | 8.40 | 5.51 | 2.88 | −24.78 |

R6 leaves less of a disappearing point and still lags single-frame
on the return. On the three fresh layouts alone the NPU first-off
residue goes from 24.40 to 9.05. Fixed spots cost slightly more than
R5, from 1.075 to 1.081 NPU image error. Slow drift rises from 2.199
to 2.202. Travel falls from 3.223 to 3.151. On the separate slow
motion chart, the middle reflection costs 0.767 on R6 GPU against
0.743 on R5 and 1.565 on Full. The nearly four-frame pulse still
favours Full at 6.563 against 6.660 on R6.

## Recorded detail and motion

These are 96 resampled clip and size pairs per route with registered
reference pictures. Average each percentage change against the
corresponding Lab 13 Full mode. Lower error is better. Motion uses
the same accepted correspondences in the reference. The
[exact 1080p specialist comparison](PANEL.md) asks a separate
question. Its 2× single-frame accuracy still favours Full.

| Route | Image | Motion | Lower image error |
|---|---:|---:|---:|
| GPU single | −1.49% | +0.54% | 72 / 96 |
| NPU single | −1.43% | +0.83% | 73 / 96 |
| R6 GPU jitter | −7.31% | −3.20% | 96 / 96 |
| R6 NPU jitter | −7.17% | −3.26% | 96 / 96 |

Against R3, R6 changes mean GPU image error by +0.007% and motion
by +0.030%. The corresponding NPU changes are +0.006% and +0.029%.
The benefit is concentrated in specific visible problems. Each R6
history route beats its own centred single-frame image error on only
42 of 96 pairs. This is the reason to keep history optional.

The [eight overlay rectangles](HIGHLIGHTS.md#what-failed) are regression
checks on a resampled approach and include some background. This scene
informed development. Text and imagery were resampled together.

| NPU jitter, image RMS | Full GPU | R3 | R5 | R6 |
|---|---:|---:|---:|---:|
| 1278 × 718 | 4.482 | 4.829 | 5.036 | 4.830 |
| 853 × 480 | 5.902 | 5.732 | 5.821 | 5.732 |
| 640 × 360 | 7.610 | 7.051 | 7.018 | 7.060 |

At the largest of the three sizes, R6 recovers over 99% of the
image-error increase from R3 to R5. Full remains better in those
rectangles. R6 gives up 0.009 levels relative to R3 at the smallest
size. Centred single-frame results stayed the same.

## Automatic phase recovery

A change in accumulated pixels can alter later motion estimates.
In the [phase stress tests](PHASE.md), 20 decisions changed across
10 of 2,582 replays relative to the sparse-scene build. Post-event
errors rose from 2,260 to 2,264 in 93,207 decisions. Both builds
finished 18 runs on the wrong phase. All 19,614 decisions before
the events were correct. The largest loss was five frames in
`ac7f_t2` with a three-step label shift at draw 15.

On 24 separate 1080p windows with uninterrupted correct labels,
both builds missed 22 of 1,016 decisions in three clips. GPU and
aligned NPU agreed on all decisions. Those windows are challenging
even without a label error. Compare [known-order tests](PANEL.md)
separately to evaluate the spatial network.

## Verification

The host effects chain passed Vulkan validation with 1,684 frames
in the usual test and 1,866 with direct R8 input. The Android library
passed the app's ABI check. A static Mesa Turnip compile for Adreno
740 went from 1,513 to 1,619 instructions in this half-resolution
shader compared with R4.1. Both used 16 registers and 50 category 5
instructions, with room for six waves per core and no register spills.
That estimate cannot predict device timing.

From `integration/droiddeck-dev/zerosr`, run the following commands with NumPy.
The first rebuilds the 48 distinct point input sequences and checks
the ledger, response and output associations of 288 replays. It does
not need the original game pixels.

~~~sh
archive=measurements/evidence/temporal/extinction-27.json
python3 temporal_bench/extinction_pairs.py "$archive" --regenerate
python3 temporal_bench/phase_trace.py "$archive"
~~~

[The evidence](evidence/temporal/extinction-27.json) binds the earlier
recordings, R3, sparse phase, R5, overlay and local controls by digest.
To generate a fresh point trial, pass the host chain to
`temporal_bench/point_chart.py`. Use `--single` for centred input,
`--full` for the old Full chain or `--worker` with the matching
integer reference. The default uses the continuous GPU with history.
