# From Zero Lab 13 to continuous ZeroSR

For the 26 December weights and the comparison under a common
reconstruction filter, see [Choosing a ZeroSR route](CONTINUOUS.md).

**The spatial networks made the larger difference.** At the same output,
the new NPU route reduced error the most, including where 13 had a
specialized network. The GPU route was faster than both Grid choices
in the jittered test. Switching on jitter itself gave mixed results.

This comparison fixes the workspace side at `ab6abd6c`, before any
further work on accumulation. See [the learned history comparison](LEARNED.md)
for the follow-up against these same release outputs. The reference is
[dd-zero-13](https://github.com/daniel-h-0/zerofg-neuron-plus/tree/dd-zero-13),
commit `b40c3fca5fca0f050c825afb85631a7cfb92fafd`. Both use the same
DroidDeck base `cc7a51d`. The hardware run used the released SR worker,
its two contexts and QNN libraries from the Lab 02 runtime packaged
with 13. All 47 compositor headers from that tag matched the staged
build, whose compositor digest matched the one in the Lab manifest.
These were offscreen replays of the code in each build. They did not
replace or run the installed app.

## Same device, same input, same processor

Each row compares two routes on an AYN Thor with Adreno 740 and Hexagon
v73. A negative number means less error. Detail measures contrast that
lines up with the reference, expressed as a change in percentage points.
It can rise while the image gets noisier. The three comparisons behind
each mean are a forest walk at 960 × 540, a town turn at 1280 × 720 and
a strafe at 1365 × 767. Each goes to 1920 × 1080.

| New route vs release | Input | Image error | Motion error | Detail |
|---|---|---:|---:|---:|
| GPU vs Grid Lite | Single sample | −3.28% | −1.77% | +1.14 |
| GPU vs Grid Full | Single sample | −2.69% | −1.07% | +0.69 |
| NPU vs NPU | Single sample | −7.17% | −7.12% | +0.44 |
| GPU vs Grid Lite | Four-phase jitter | −2.02% | −0.93% | +1.76 |
| GPU vs Grid Full | Four-phase jitter | −1.35% | −0.14% | +1.59 |
| NPU vs NPU | Four-phase jitter | −5.01% | −4.82% | +2.52 |

- **540p is the hard case.** With jitter, Grid Full just beat the GPU
  on this walk, 10.96 vs 10.99 luma RMS. With jitter off, the NPU
  change reduced error from 11.45 to 10.78 but also reduced aligned
  detail from 33.25% to 27.89%. The release resolves some foliage
  with more contrast and more shimmer.
- **720p shows the other side.** With jitter the NPU change improved
  detail from 66.20% to 74.53% and reduced image error from 3.93 to
  3.65. GPU recovered 70.22% against Full's 66.51%, with slightly
  higher motion error.
- A different scene plays at each size here. Use the crossed tests
  below to separate the effect of render size from the scene.

## Jittered replay cost

Median milliseconds at nominal 60 source frames/s, DD-Turnip 1.9.0,
GPU observed at 615 MHz. NPU columns show GPU work / HTP execution.
These can overlap. The HTP timer excludes input preparation and display.
The NPU path buffers one source frame on both builds. These numbers
cannot predict game frame rate, input latency or scanout.

| Input | 13 Lite | 13 Full | New GPU | 13 NPU | New NPU |
|---|---:|---:|---:|---:|---:|
| 960 × 540 | 1.91 | 2.60 | 1.54 | 1.18 / 0.79 | 1.34 / 1.38 |
| 1280 × 720 | 2.86 | 4.68 | 1.96 | 1.41 / 1.17 | 1.61 / 2.05 |
| 1365 × 767 | 3.19 | 5.17 | 2.12 | 2.61 / 1.93 | 1.74 / 2.33 |

13 uses dedicated 2× and 1.5× models at the first two sizes. Away from
them the GPU uses the earlier continuous Grid head and the NPU returns
Grid features. The new routes use a continuous correction field at all
three. The old NPU wins on cost at its two special ratios.

## Eight render sizes, three scenes per size

The [host tests](SPATIAL.md#what-changes-with-render-size) cross every
camera with every size. GPU ran the Vulkan chain. For the new NPU, the
host injected the quantized reference at the correct one-frame delay.
Only the Thor table compares to **13's NPU**. Here the common reference
is **13's Grid Full**. Counts show how often each error fell.

| Route | Input | Image error | Motion error | Detail |
|---|---|---:|---:|---:|
| GPU | Single sample | −2.97% (24/24) | −2.04% (22/24) | +1.46 |
| NPU | Single sample | −6.12% (24/24) | −6.32% (24/24) | +1.27 |
| GPU | Four-phase jitter | −1.72% (20/24) | −1.14% (19/24) | +1.70 |
| NPU | Four-phase jitter | −4.02% (24/24) | −3.46% (24/24) | +3.02 |

For GPU with jitter, image / motion changes against Full were
−0.28% / +0.33% at 540p and −0.35% / +1.25% at 720p. Across the other
six sizes they were −2.19% / −1.78%. On single-sample input with
sharpening at zero on both sides, GPU still improved both errors in
24/24 cases, by 3.12% and 2.61% on average. The antialiased input
is a separate third test. For example, its GPU image error fell 3.71%
against Full but motion error rose 0.39%.

### What turning jitter on bought each route

These are paired changes from the same route's ordinary spatial output.
The renderer drew the scene again with subpixel offsets. Both runs use
the same camera, time and high-sample target. With jitter on the
accumulator also takes over the final sharpening.

| Route | Image error | Motion error | Detail |
|---|---:|---:|---:|
| 13 Lite | −1.28% | −0.99% | −2.12 |
| 13 Full | −1.20% | −0.99% | −2.32 |
| GPU | +0.08% | −0.08% | −2.08 |
| NPU | +1.02% | +2.03% | −0.56 |

A better single-frame predictor leaves less room for the original
accumulator to help. These three moving cameras do not establish that
jitter always hurts. They rule out a general recommendation to enable
it on the strength of the network change alone.

## Protocol and evidence

- [Case scores, hashes and timings](evidence/temporal/zero13.json)
  include the release identities and the digest of each aligned
  readback. The host rerun reproduced all three published scores for
  Lite, Full, GPU and the NPU reference to four decimal places across
  all 72 scene, size and sampling combinations.
- Use the [chain replay](../temporal_bench/README.md) with the respective
  compositor headers and matching worker protocol. Grid strength is 1.
  Use `grid=lite`, `grid=full` or `grid=npu` on the release. On the new
  build use `grid=any` or `grid=npu npu_knots=1`. Both use `npu_sync=0`.
  Single-sample input uses `pattern=off`, `temporal=0` and sharpness
  20% on 13, 10% on the new GPU or 0% on the new NPU. Jitter uses
  `pattern=rgss`, `temporal=1` and the same 20% display sharpening.
  Frame generation stays off.
- Render 24 frames per case at 30 fps scene time. Score sources 14–23
  against 64-sample truth, including source 13 as the predecessor.
  Drain one extra submission on NPU. For all 30 runs
  [readback.py](../temporal_bench/readback.py) checked the actual
  correction, source and, for jitter, phase lock on all 11 frames.
  The 15 timing runs separately cycled 192 frames with `PACE=60`,
  omitted the first 72 submissions, and passed those checks on all
  120 remaining submissions each.
- [score.cpp](../temporal_bench/score.cpp) measures luma RMS error
  and the RMS change of lightly blurred error along true motion,
  excluding out-of-bounds and class mismatches. Detail projects the
  output's high frequencies onto the reference's. Average the percent
  changes per pair, giving every case equal weight. The
  [offline tests](../tests/quality/test_zerosr_temporal_evidence.py)
  check these denominators and key comparisons.
