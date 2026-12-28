# ZeroSR R8 · keeping a smooth gradient smooth

Two small errors can turn a plane into a grid. A network can predict
a repeating correction at the same offset in each source cell. Also,
a diagonal background can change so little from one projection to the
next that the overlay detector treats it as a fixed HUD. The error then
depends on which projection is showing.

R8 keeps the weights, input sizes, worker protocol, tracker, saved history
and defaults from [R7](TRACKING.md). It changes the display for both
continuous paths. This is a separate check from the [original canopy
and sky repair](EXTINCTION.md#the-reported-crops).

## One frame

With the correction disabled, interpolation already reproduces a
plane to within texture sampling and 8-bit rounding error. The
[spatial shader](../compositor/zsr_out.frag) compares the centre to
the average of the left and right samples, then the upper and lower
samples. Sum the absolute differences and take the maximum over RGB
so that a colour boundary at constant luma still counts as an edge.

On linear slopes with measurable contrast, fade out small corrections.
Keep a correction at full strength by 0.4 levels of curvature or four
levels of predicted detail. The five bilinear reads were already there.
The cubic base, near-native fade, missed-packet shader and clamp retain
their previous behaviour.

The table counts interior samples more than half a brightness level
from the exact plane, with a tolerance of one millionth. A value exactly
halfway between two display levels accepts either. Output is 1920 × 1080.

| Input | Samples | Lab 13 Full | R7 GPU | R7 NPU | R8 GPU and NPU | Zero correction |
|---|---:|---:|---:|---:|---:|---:|
| 960 × 540 | 136,840 | 66 | 6,283 | 3,645 | 0 | 0 |
| 1280 × 720 | 76,944 | 713 | 3,543 | 3,160 | 0 | 0 |
| 641 × 361 | 306,156 | — | 67,725 | 37,210 | 7,202 | 7,202 |
| 1119 × 629 | 101,483 | — | 13,121 | 8,779 | 2,279 | 2,279 |
| 1479 × 832 | 57,490 | — | 3,279 | 2,903 | 1,417 | 1,417 |
| 1728 × 972 | 42,326 | — | 1,129 | 1,223 | 87 | 87 |
| 1919 × 1079 | 34,079 | — | 1,851 | 1,764 | 735 | 735 |
| 960 × 720 | 102,536 | — | 5,928 | 2,517 | 0 | 0 |

All five summary values match the control on both routes at every size.
The largest remaining error is 0.580 levels. RMS excess beyond rounding
is below 0.004 levels. These are interiors of grey slopes. A coloured
edge, a point light and an oblique textured wall require separate tests.

## Four projections

A complete cycle supplies four reads at the same unshifted coordinate.
Only consider suspected overlays that are locally straight in all three
channels. The [accumulator](../compositor/jsr_acc.frag) uses the local
gradient to predict the brightness offset at each projection. A good
fit must explain a measurable span, reduce the luma error and leave
little unexplained change in every colour channel. Show the cycle mean
where that succeeds. Otherwise favour the current unshifted read on
the slope. A fixed overlay has no span. Outside this case retain the
existing placement and history checks.

Each value below is the RMS frame-to-frame change in error in 8-bit
levels. A constant brightness bias cannot increase that score. The
ledger also records absolute RMS error, peak and temporal dispersion.

| Scene | Full | R7 GPU | R7 NPU | R8 GPU | R8 NPU |
|---|---:|---:|---:|---:|---:|
| 2×, all slopes | 2.861 | 2.201 | 2.200 | 0.286 | 0.280 |
| 2×, integral projections | 3.213 | 2.429 | 2.428 | 0.099 | 0.079 |
| 1.5×, all slopes | 3.447 | 2.201 | 2.200 | 0.269 | 0.268 |
| 1.5×, integral projections | 3.824 | 2.416 | 2.418 | 0.225 | 0.225 |
| 2×, scene beside HUD | 2.310 | 2.275 | 2.276 | 0.250 | 0.247 |
| 1.5×, scene beside HUD | 2.295 | 2.270 | 2.268 | 0.230 | 0.230 |

Full used its automatic tracker. On the chart alone it selected a
different phase on 10 and 13 of the 17 votes respectively. Beside the
HUD it got all votes right at both scales. The continuous tracker got
all 170 votes right per arm. The control also holds at unequal ratios.
Over the six extra input sizes R8 scores 0.258–0.294 on all slopes.

Fixed overlays had zero temporal error on both routes and sizes.
**Changing overlays are ambiguous.** A pulse applied after projection
can resemble the change expected from a jittered gradient. The worst
increase in RMS change of error was on the GPU at 2× for the repeating
pulse, from 0.726 to 0.768. Check fades, drifting light and weak pulses
separately in the ledger. Do not average them into the scene.

## What stayed the same

The host replay saves a separate copy of the RGBA8 history attachment.
First compare the visible output from the uninstrumented R7 executable
against a trace build using the same shaders. Then compare the R7 and R8
saved histories byte for byte. All 510 voted images from the gradients
matched across GPU, integer worker and zero correction.

On the [point chart](../temporal_bench/point_chart.py) the same check
matched all 1,584 voted images across 24 layouts and two learned routes.
For each of three spot widths the mean remaining peaks on the first,
second and third draws after extinction and the signed returning peak
error matched to six decimals in every layout. This checks the display
as well as the saved state.

Retesting the original Ace Combat 7 canopy and sky with four phases
gave the same six crop measurements as R7 on each route. The NPU
canopy grid remained 0.063, sky fine variation 0.595 and sky change
1.105. In the [original single-frame validation](LUMA.md) the largest
PSNR change was less than 0.0001 dB. Full still leads on average.
Avoid inferring a general increase in detail from the chart.

A second pass over all 72 [known-motion cases](PAN.md) kept the
inputs, targets and phase decisions fixed relative to R7. At rest,
four-phase RMS change on the nine sheets fell from 0.999 to 0.985
(GPU) and 0.992 to 0.978 (worker) on the 2× centre samples. At 1.5×
with area sampling it fell from 0.601 to 0.575 and 0.594 to 0.568.
The other four combinations were between these relative gains.
Unaligned fine signal rose by up to 0.0011 levels at rest. During
the pan the absolute change in the pooled motion score stayed below
0.002 levels. The sharp 1.5× pan still favours Full. As in the
original test, use the archived Full run for comparisons. A fresh
Full pass matched only 52 of the 72 complete output hashes.

On the private [registered game windows](TRACKING.md), all 96 paired
replays stayed within 0.002% of R7 on both image and motion error.
Grain and grid moved by less than 0.006% each. The largest absolute
change in either image or motion error on the separate rendered bank
(96 inputs × two modes × two routes) was below 0.030%. These checks
reuse the existing windows and renders.

On the laptop a Turnip compiler check for Adreno 740 retained eight
maximum waves per core for the accumulator and twelve for the
single-frame output. The static instruction counts rose from 1,513 to
1,740 and from 363 to 374 respectively. The extra cycle check can
sample three earlier pictures on suspected overlay pixels. No device
time or coverage is implied by these compiler figures.

## Reproduce

The [generator](../temporal_bench/ramp_chart.py) uses horizontal,
vertical, diagonal and 2:1 slopes in both orientations and polarities.
There are 96 nonzero slopes, of which 16 have integral values at all
four projections. A symmetric pixel footprint preserves the exact
brightness of a plane. Round the projected input to 8 bits, leave the
target continuous and discard clipped regions, cell seams and a
five-texel margin. The smaller overlay panels omit the four steepest
diagonals. Evaluate the last eight of 24 frames and the seven successive
differences. Luma is (R + 2G + B) / 4.

Verify the [gradient ledger](evidence/temporal/ramps-27.json) and
[point history](evidence/temporal/ramp-history-27.json) from the ZeroSR
directory with NumPy. The optional `--regenerate` reconstructs the
point inputs and checks the source hashes.

~~~sh
e=measurements/evidence/temporal
python3 temporal_bench/ramp_scores.py "$e/ramps-27.json"
python3 temporal_bench/ramp_history.py "$e/ramp-history-27.json" --regenerate
~~~

To render afresh use the [same host builds](PAN.md#reproduce) for
Full, R7 and the integer worker. Build the trace control from the new
harness with R7 headers. Use a fresh folder and the patched DroidDeck
C++ source tree. Keep binary versions fixed for the hash checks.
The current GPU runs the continuous network. The worker supplies a
matching simulated integer packet on every draw. The zero arm feeds
neutral packets through the same decode. There is no extra sharpening
for the continuous single frame. Temporal runs and the Lab 13 control
use the 20% setting as in [the registered comparison](TRACKING.md).

~~~sh
sh temporal_bench/build_chain.sh "$cpp" "$work/control" 0fd6685c
sh temporal_bench/build_chain.sh "$cpp" "$work/r8"
python3 temporal_bench/ramp_chart.py "$full" "$r7" "$work/r8" "$worker" \
    "$work/control" "$work/ramps-27.json"
python3 temporal_bench/ramp_history.py "$work/ramp-history-27.json" \
    --render "$r7" "$work/r8" "$work/control" "$worker" --ramps "$work/ramps-27.json"
~~~

Use `ramp_scores.py --baseline` to point to the matching natural-motion
baseline if building with a different toolchain. Never use a traced
replay to measure performance.

## Post motion on the same slopes

The centred-source vote can win on an entire chart of jittered slopes.
It still clears shifted history. A locally linear region can now use
the four unshifted colours for display when their differences fit the
projection. A fixed overlay has too little variation to pass that test.

The [paired GPU replay](evidence/temporal/post-ramps-27.json) compares
the post path at `ab8d8901` and `8018a907` against the input and label
hashes above. All 36 region scores improved in luma RMS. All 28 temporal
regions also improved in frame-difference RMS. At 960×540 the exact
subset went from 2.3251 to zero, the fixed overlay from 0.3066 to 0.3016
and the pulse from 0.6870 to 0.4192. The ten temporal pairs kept the
same phase choices and the same bytes in the history attachment, with
14 post draws after 17 locked frames in each. The eight spatial pairs
recorded no post draws. These tests measure analytic slopes only.

From the ZeroSR root, build a chain for each revision as above and run

~~~sh
python3 temporal_bench/post_ramps.py "$work/post.json" --render "$before" "$after"
python3 temporal_bench/post_ramps.py measurements/evidence/temporal/post-ramps-27.json
~~~

The replay explicitly requests post motion on both sides. Its history
check compares the two post builds, independently of the standard route.
