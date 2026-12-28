# ZeroSR when the render size changes · 27 December 2026

**Use the GPU profile for dynamic resolution.** Both spatial networks
handle arbitrary ratios. The GPU can supply a correction on the first
draw at a new size. The NPU has to prepare a graph and match its reply
to a buffered picture. Its profile makes more sense when the game holds
a resolution for a while.

The laptop replays below use the Vulkan compositor with 1920 × 1080
output. A [fixed-input test](#holding-the-picture-still) isolates the
networks from the change in source sampling. No timing here measures
a game or HTP execution on the Thor.

## Crossing 1.5× and 2×

On the same camera frames, move just the width or just the height one
pixel at a time from −2 through +2 around 1280 × 720 and 960 × 540.
For each of the four steps, measure the RMS difference in eight-bit
luma between the two displayed pictures. Compare the mean of the two
steps touching the centre to the mean of the outer two steps. A large
positive difference indicates an extra jump at the exact ratio.

| Mode | Grid Full mean | Grid Full worst | Continuous GPU mean | GPU worst | NPU estimate mean | NPU worst |
|---|---:|---:|---:|---:|---:|---:|
| [Single frame](evidence/temporal/neighbor-single.json) | +3.24% | +15.06% | −1.68% | −0.48% | −1.65% | −0.39% |
| [Four phases](evidence/temporal/neighbor-jitter.json) | +1.16% | +7.21% | −0.45% | +0.38% | −0.44% | +0.47% |

Each row covers 24 combinations of three cameras, two ratios, two axes
and two sampling modes (one sample or 2 × 2 coverage). Four pictures
per size, starting at frame 0 or after 14 warmup frames. Each size has
its own history. Grid Full runs in the same replay as the continuous
models, so this isolates the size response from other Lab 13 differences.
The NPU estimate uses an integer reference, with all corrections on time.
The continuous models use zero spatial sharpening and the temporal
display uses 20%. These differences include ordinary changes in source
sampling. They measure continuity. Fidelity needs a separate reference image.

### What caused the jump in Lab 13?

Repeat those 24 sweeps per mode with the [release worker](WORKERS.md).
Then change **only** the centre point, making Lab 13 run the same
general model it uses on either side. Hold the source pixels, frame
order and display filter fixed. A second control keeps the old worker
and changes the reconstruction filter.

| Path | Single mean / worst | Jitter mean / worst |
|---|---:|---:|
| Lab 13 NPU | +8.14% / +38.21% | +5.09% / +20.54% |
| Lab 13 NPU, general model throughout | −0.88% / +0.03% | −0.39% / +0.23% |
| Lab 13 GPU Full, general model throughout | −0.94% / −0.15% | −0.45% / +0.27% |
| Lab 13 NPU with the current filter | +11.11% / +42.48% | +5.46% / +17.11% |

Both worst release-worker cases were the town turn with 2 × 2 coverage
around 960 × 540. For the single-frame horizontal sweep, holding the old
model fixed changed +38.21% to −0.69%. The continuous NPU scored −2.29%
there. For the vertical jitter sweep the corresponding changes were
+20.54%, −0.18% and −0.76%. The effect mostly comes from switching models.
A new filter alone leaves the jump. Each percentage compares two sets
of one-pixel transitions. It is independent of the absolute amount of
detail recovered or of shimmer while a scene moves.

The [single](evidence/temporal/neighbor-workers-single.json) and
[jitter](evidence/temporal/neighbor-workers-jitter.json) reruns used
the original Lab 13 GPU binary for Full and its two NPU specialists
with integer inference. Two passes, one with integer-valued products
in CUDA float32 and one with the NumPy reference, reproduced every worker
step. Full varied by up to 0.0002 luma RMS in four sweeps. The current
GPU and NPU results reproduced all the original steps in the table above.
Each pass used 216 distinct input sequences. The general-only binaries
also reproduced both release outputs one pixel below each anchor width.


## Holding the picture still

**The GPU model changes less than the integer NPU model.** Neither
model has its biggest step at 1.5× or 2×. With the same 144 luma
patches at every size, the largest RMS step across all seven paths
was **0.026** on GPU and **0.171** on NPU, in levels out of 255.
The latter occurred at 557 × 313 → 558 × 314. Integer kernel
quantization permits small jumps even with smoothly varying weights.

These are changes in the predicted correction alone. For each step
integrate the squared change over the entire shared quadratic surface
in each of 20,736 cells, average the integrals, then take the square
root. Each entry below gives the **mean / maximum** across steps.

| Render sizes into 1920 × 1080 | Steps | GPU | NPU reference |
|---|---:|---:|---:|
| Width +1, height rounded to 16:9 | 1,439 | 0.0168 / 0.0261 | 0.1037 / 0.1705 |
| Width +1 at height 1080 | 1,439 | 0.0096 / 0.0173 | 0.0698 / 0.0970 |
| Height +1 at width 1920 | 809 | 0.0127 / 0.0219 | 0.0795 / 0.1048 |
| Width +1 at height 540 | 1,440 | 0.0128 / 0.0161 | 0.0912 / 0.1561 |
| Width +1 at height 720 | 1,440 | 0.0114 / 0.0152 | 0.0842 / 0.1385 |
| Height +1 at width 960 | 810 | 0.0176 / 0.0211 | 0.1089 / 0.1607 |
| Height +1 at width 1280 | 810 | 0.0157 / 0.0194 | 0.0982 / 0.1480 |

The [GPU](evidence/spatial/scale-steps-gpu-27.json) and
[NPU](evidence/spatial/scale-steps-npu-27.json) records include the
four steps around each old specialist where a path crosses it.
At 960 × 540 the two horizontal steps into and out of that size
measure 0.0122 and 0.0144 on GPU, 0.0809 and 0.0948 on NPU. At
1280 × 720 they measure 0.0122 and 0.0115, 0.0700 and 0.0972.
Local changes can be larger. Across every path, the largest single
cell RMS was 0.47 and 1.52 respectively. The largest change at one
knot was 0.79 and 3.73.

The [probe](../spatial/scale_steps.py) evaluates the exported R8
GPU weights in float32 and runs the C++ integer reference on CPU.
Both use the packed correction, display taper and 0% sharpening.
The sweep spans one quarter to full size on each varying axis,
excluding the native-size bypass. It omits pixel placement,
contrast limits, history and the effect of resetting or waiting
for a worker. For visible changes see the camera tests above and
the [35-size translation test](LUMA.md#moving-the-same-picture-at-35-sizes).

From the ZeroSR directory, use the same validation bank as that test.
The GPU source digest names the weight header. The NPU digest names
the compiled worker, whose bytes depend on the toolchain and CPU.

```sh
g++ -std=c++17 -O3 -march=native -ffp-contract=off spatial/knots_ref.cpp -o "$work/ref"
python3 spatial/scale_steps.py "$bank" "$work/gpu.json" --gpu compositor/zsr_weights.h
python3 spatial/scale_steps.py "$bank" "$work/npu.json" --worker "$work/ref"
```

### How sharpening affects a resize · 28 December

At **10% sharpening** the mean step on the 16:9 path rises by
0.0009 levels on GPU and 0.0043 on the NPU reference. At **100%**
it rises by 0.0094 and 0.0467. These are R8 single-frame results.
Jitter uses a separate display control after reconstruction.

Each row covers the same 8,187 changes with the same chart. The
first column of numbers averages the 1,439 width steps with height
rounded to 16:9. The last two columns take the maximum over all seven
paths. A single cell can move more than the chart average.

| Route and sharpening | Mean step at 16:9 | Largest chart step | Largest cell step |
|---|---:|---:|---:|
| GPU 0% | 0.0168 | 0.0261 | 0.47 |
| [GPU 10%](evidence/spatial/scale-steps-gpu-10-28.json) | 0.0177 | 0.0287 | 0.47 |
| [GPU 100%](evidence/spatial/scale-steps-gpu-100-28.json) | 0.0262 | 0.0584 | 0.68 |
| NPU 0% | 0.1037 | 0.1705 | 1.52 |
| [NPU 10%](evidence/spatial/scale-steps-npu-10-28.json) | 0.1080 | 0.1731 | 1.58 |
| [NPU 100%](evidence/spatial/scale-steps-npu-100-28.json) | 0.1504 | 0.2693 | 2.31 |

**One vertical sweep peaks at 1.5×.** At 10% sharpening on the
NPU reference, going from 1280 × 719 to 1280 × 720 measures 0.1437,
the largest of 810 steps at this width. Going on to 721 measures
0.1114. The single continuous model uses the same formula on both
sides. The larger step is below the maximum across all seven paths.

For maximum sharpening the largest GPU step is at 1823 × 1025 to
1824 × 1026, inside the range where sharpening fades toward native.
The largest integer step is at 628 × 353 to 629 × 354. Neither
coincides with the 1.5× or 2× switch in Lab 13. To repeat, add
`--sharp 10` or `--sharp 100` to either command above and use a
fresh output file. With no flag, both earlier reports reproduced
byte for byte.

Sintel © copyright Blender Foundation | www.sintel.org | CC BY 3.0.

### Which integer weights move?

For every one-pixel change above, compare the two sets of kernels
that the host prepares for the NPU. Count a code each time a signed
eight-bit coefficient changes. One coefficient can change at many
steps. The first layer has 800 codes, the next two have 4,608 and
2,304, and the output has 64.

| R8 sharpening | First layer | Second | Third | Output |
|---|---:|---:|---:|---:|
| 0% | 66,786 | 203,049 | 246,834 | 19,160 |
| 10% | 66,584 | 202,494 | 247,993 | 19,347 |
| 100% | 70,306 | 217,722 | 273,651 | 20,454 |

At 0%, 7,590 of 8,187 steps change at least one first-layer code.
Every step changes at least one code in each subsequent hidden layer.
The [counts by path](evidence/spatial/kernel-steps-28.json) also record
changes to the floating-point scales. The relative RMS divides the
pooled norm of the weight changes by that of the starting weights,
after multiplying each code by its channel scale. This distinguishes
movement of the filters from movement of the integer codes. Neither
alone measures a visible jump. The chart above tests the resulting
correction with all layers active.

Use the same `npu_sr` directory for both commands. The probe exports its
compiled tables and slopes for checking against the supplied header.
It uses the CPU graph builder without starting a worker or contacting
the device.

```sh
g++ -I npu_sr -std=c++17 -O3 -ffp-contract=off spatial/kernel_steps.cpp -o "$work/kernel-steps"
python3 spatial/kernel_steps.py "$work/kernel-steps" npu_sr/knot_weights.h "$work/kernels.json"
```

### Every width and height at 1080p

At the default 0% sharpening, the largest relative change in each R8
layer was near native size. The output layer changed most from
1920 × 1075 to 1920 × 1076, where its weights moved by 1.43% of their
starting norm. This includes the effect of quantization. The display
also tapers the predicted correction as the render size approaches
native. A large change in relative weight need not show up on screen.

The [complete scan](evidence/spatial/kernel-domain-28.json) crosses
every integer width from 480 to 1920 with every height from 270 to
1080. That gives 1,168,651 shapes, including extreme aspect ratios
and the native size where the display would bypass inference. Count
each horizontal or vertical neighbour pair once. There are 1,167,840
width steps and 1,167,210 height steps.

| Layer | Width steps changing any code | Height steps changing any code | Largest relative change in width / height sweeps |
|---|---:|---:|---:|
| First | 1,039,404 | 1,131,989 | 0.48% / 0.55% |
| Second | 1,167,650 | 1,167,210 | 0.55% / 0.70% |
| Third | 1,167,810 | 1,167,210 | 0.56% / 0.71% |
| Output | 955,364 | 1,109,611 | 0.93% / 1.43% |

The [scanner](../spatial/kernel_domain.py) calls the same probe in
small batches and resets between rows or columns. It also reports the
number of individual codes that changed, changes to floating-point
scales and the first pair attaining each maximum. Run it on the host
with the binary above.

```sh
python3 spatial/kernel_domain.py "$work/kernel-steps" npu_sr/knot_weights.h "$work/domain.json"
```

### Checking whether fixed filter directions survive int8 rounding

An experimental variant can fold scale and sharpening into a positive gain
per output channel of the third hidden layer and keep the first two layers
constant. Normalizing each channel by its peak should then give the same
integer codes, even when the final head and the physical scales change.
A coefficient close to a half-integer can still round differently after the
six terms are combined in float32.

Use [kernel_margin.py](../spatial/kernel_margin.py) on a header trained
with these constraints. R8 allows its filters to turn and does not meet
this condition. The tool estimates the distance from each of the 2,304
third-layer weights to a rounding boundary. It includes the deviations
from a common direction after export and estimates the effect of rounding
on the previous norms, the combined filter, its peak and the final division.
It uses the cubic Bernstein coefficients to bound the gain between sizes,
allowing for unequal axes and the entire sharpening range. Negative slack
or a tie needs investigation. This is a numerical diagnostic under the
usual binary32 rounding assumptions.

To check a particular host build, set `trial` to a directory containing
`npu_sr/knot_model.h` and the corresponding `npu_sr/knot_weights.h`.
Use a separate output file for each run.

```sh
g++ -I "$trial/npu_sr" -std=c++17 -O3 -ffp-contract=off spatial/kernel_steps.cpp -o "$work/plain"
clang++ -I "$trial/npu_sr" -std=c++17 -O3 -march=native -ffp-contract=fast spatial/kernel_steps.cpp -o "$work/fused"
python3 spatial/kernel_margin.py "$trial/npu_sr/knot_weights.h" \
    --probe "$work/plain" --probe "$work/fused" --output "$work/margin.json"
```

Each probe first exports the tables it actually used. `--codes` then
returns the four int8 arrays in order for each requested shape. Compare
each with a 960 × 540 to 1920 × 1080 preparation at 0% sharpening.
The report separates the first three hidden layers from the changing
head. It also compares the hidden codes across the builds and the
third layer with the analytic calculation. The default 32,768 cases
include mixed axes, native, near-native and very small inputs. They
exercise the host graph builder. Use the display and hardware tests
separately to check picture quality and reply timing.

## Changing size during a camera move

A shifted sample can land off centre when the old history is gone.
The projection layer centres the first sample after a resize. If sizes
keep changing every few frames, the next centred interval grows to match
the longest recent stay up to seven frames. After a stay of at least
eight frames, the next change again centres just the first sample.

The [GPU test](evidence/temporal/resize-gpu.json) compares this policy
with always shifting the projection. It uses four new scenes and both
a one-pixel sequence and large jumps. Holds 1–4 give 32 pairs. Holds
5–7 give 24. After warmup, frames 16–39 change size, then 40–63 stay
at a new size. The recovery windows have different lengths to allow
the longer holds an extra phase cycle. Changes below are means of
within-pair differences. Lower image and motion RMS are better.
Detail is the change in contrast aligned with the reference.

| Window | Frames at each size | Image error | Motion error | Detail, points |
|---|---|---:|---:|---:|
| Changing | 1–4 | −20.26% | −37.52% | +12.16 |
| Changing | 5–7 | −16.43% | −32.80% | +9.89 |
| First 12 after settling | 1–4 | −5.18% | −11.51% | +3.05 |
| First 16 after settling | 5–7 | −9.49% | −17.63% | +5.46 |
| First 12 after one isolated change | One change | −2.16% | −2.72% | +1.25 |

All 56 changing pairs improved both errors in each window. With the
[neural correction disabled](evidence/temporal/resize-base.json) the two
changing rows still improved by 16.87% / 34.72% and 13.74% / 30.76%.
That isolates the reconstruction available while a worker is starting.
In both tests, the history lock schedules agreed. Every pair produced
identical pixels from frame 52 (56 for longer holds) through 63, including
the eight isolated changes. This uses a simulated clock and models the
layer's sample offsets at render time. It does not exercise a game's
swapchain implementation.

## When to start a replacement graph

The first graph can start immediately. A replacement now needs both
100 ms at the same size and eight consecutive draws there. The 500 ms
minimum between launches still applies. The projector, history and an
already running worker can make progress independently.

In [52 short trials](evidence/temporal/resize-start.json), the earlier
five-draw rule started 30 extra workers across 14 of 18 bursts with
five, six or seven frames per size. The eight-draw rule started none
during those bursts. There is a price for a single change. At a requested
30 fps, the mean time from the first settled input to starting a worker
rose from 151 to 248 ms across the two size sequences. These are host
launch observations with a mock worker. They exclude graph construction
and the wait for the first usable correction.

A separate 92-run check used the Vulkan validation layer and a strict
mock worker. It covered 46,512 inputs on both routes combined, with
two bursts in each run. At 30, 60 and 120 fps it tested every hold from
one to seven draws on both sequences. Eight additional runs used the
30 fps schedules at a requested 24 fps for holds five and seven. On
the NPU path the mock opened once per steady interval, three times in
all. No correction crossed a size change. The GPU path delivered a
correction on every draw. The requested rate sets the pacing target.
It is not a throughput result.

## Which picture reaches the output

**Defer the one-frame buffer as well as the worker.** The earlier start
rule kept the new graph closed for short stays. The compositor could
still enter its delay on draw four at 24 fps, after its 100 ms timer
expired. That duplicated the first buffered picture. Changing size
again lost the last pending one. With jitter the delay could also
start when history collection resumed, even at high rates. The
standalone NPU path now keeps the current source until both the draw
count and timer allow a replacement graph. Temporal history can still
advance independently. The first size starts normally.

In the [earlier code](evidence/temporal/holds-before.json), 450 of 7,168
draws displayed the previous source. There were 230 stretches of delay.
Of those, 222 ended with a skipped source and eight ran to the end of
a clip. In the [fixed code](evidence/temporal/holds-after.json)
every draw showed the current source. Sixty-two unaffected sequences
matched in every output byte. Image and motion errors fell on every
affected sequence.

| NPU mode | One draw late, before → after | Pairs affected | Mean image / motion change, all 56 | Affected pairs only |
|---|---:|---:|---:|---:|
| Single frame | 174 → 0 | 10 | −10.04% / −13.21% | −56.22% / −74.00% |
| Four-phase setting | 276 → 0 | 40 | −18.25% / −27.54% | −25.56% / −38.55% |

Four moving cameras at 24, 30, 60 and 120 fps used either one-pixel
changes around 720p or larger steps from 960 × 540 to 1365 × 767.
Each starts with one priming draw and changes size every one to seven
draws for the remaining 63. The simulated clock advances by 42, 33,
17 or 8 ms. Each rate has a different camera. Camera time follows
the requested draw, including when the wrong source is displayed.
Motion error includes both repeats and the jump after each repeat.
The four-phase setting follows the layer's centring rule and never
reaches a full lock during these short holds.

This isolates an unintended source-age change during resizing. The
figures are laptop Vulkan readbacks with no worker or matched replies,
before the separate change to missed-reply reconstruction. A steady
NPU stream still buffers one source frame. These percentages include
the timing error and should stay out of any ranking of model weights.

## Repeating the tests

Use [neighbors.py](../spatial/neighbors.py) with the host replay, renderer,
`--grid-full` and `--reference` pointing to the integer worker. Add
`--accumulator` for the four-phase sweep. The two columns of changes
in each JSON step are RMS luma and the 99th percentile. For the other
tests see the [paired camera moves](../temporal_bench/README.md#picture-quality-during-a-resize)
and [paced replay](../temporal_bench/README.md#resize-during-a-jittered-camera-turn).
The image tests use the models through `552795d6` and the sampling rule
in `dcc8ca83`. The start comparison uses `checkedlive` for five draws
and `guard7live` for eight (`e4e40741`). The short trials allow worker
cancellation. The longer trials require clean retirement. The files
include hashes of the replay binaries used for each test.

For the worker controls, replace `--grid-full` with
`--lab13 "$controls"`. Keep `--reference` and both default sharpness
values. [neighbor_workers.py](../spatial/neighbor_workers.py) reads the
following files under that directory. Symlinks are sufficient.

| File | Contents |
|---|---|
| `zerosr15/`, `zerosr20/` | [Release plans and quantization](../temporal_bench/README.md#qualifying-spatial-defaults) |
| `full`, `worker` | Lab 13 replay, GPU and NPU roles. Use the worker replay with residual and feature packet support. |
| `features` | [Grid Lite reference](../spatial/grid_features.cpp) |
| `common` | [Current filter with the old network inputs](../tests/resolve/network_control.py) |
| `general-gpu` | Test build of Full omitting the two exact choices in `jsr_select_grid_model` in `jitter_sr_hook.h` |
| `general-worker`, `general-features` | Copies of the worker and features builds with just the `return 3` and `return 4` branches removed from `zsr_side` in `zsr_npu_proto.h` |

Build the controls in private host trees. The two saved results also
include a digest of the preceding sweep and a digest per camera, mode
and ratio of the first pass's input, reply and output identifiers.
