# ZeroSR resolve tests

The replay runner and the measurements here cover the four-phase resolve (`tsr=0`). The default
temporal stage since 2026-12-21 is the accumulator (`jsr_acc*.frag`), judged by the
[temporal bench](../../temporal_bench/README.md). `check.py` checks the embedded modules of both.

For the accumulator's partial motion tiles, run
`python3 -B tests/resolve/cost_edges.py /path/to/patched/app/src/main/cpp` from the ZeroSR
directory on a Vulkan host with Python, NumPy and a C compiler. This builds a temporary
[chain replay](../../temporal_bench/README.md) and reads its first cost target on warm frames.
A jittered chart has moving samples in the interior and a flat border. The zero-motion cost
must vanish at the border, including the padded columns and rows. The test covers an aligned
640×352 control and odd width, odd height and both. The extra readback invalidates timings.

For accumulator readback validity, run
`python3 -B tests/resolve/replay_state.py /path/to/patched/app/src/main/cpp`
from the same directory. This checks the display against an untraced
control, fills the staging buffer with a marker before first use, and
exercises an exact repaint, a dropped input, spatial bypass and two
mode changes. The [state flags](../../temporal_bench/README.md)
distinguish a first vote from a motion sample.

Use this runner to compare changes to the three fragment shaders on the same device.
It runs the motion summary, camera gate and final resolve against identical histories.
With history disabled it draws only the spatial resolve. The test uses linear clamp
sampling, one mip level, four vertices and the compositor's descriptor and push layouts.
It accepts a prepared R8 residual. Grid and Hexagon inference are outside the timing.
See the [spatial Grid input check](SCENE.md) for the compositor path that reads
the scene descriptor directly.

See [Temporal detail](#temporal-detail) for phase behavior and [the Thor
comparison](#guard-comparison-on-thor) for image quality. The separate
phase study lives in `tools/thor-npu/ideas/neural_upscale/comparison/phase/`
in the full Thor workspace. The Android source export omits its fixtures.
For command recording, routing and the full effects chain, use the [suite replay](../../suite/README.md).

## Shader and pixel checks

On Linux use PowerShell 7, a Vulkan graphics driver, a C++ compiler and Python with NumPy.
Take `glslc` and `spirv-val` from Android NDK 28.2.13676358: another `glslc` emits other words.
Save a reference before editing any shader. The paths are those of the development workspace; in the
Neuron+ repository `$x` is `integration/droiddeck-dev/zerosr/tests/resolve`. The binary is named `replay.exe` so the commands below work as
written.

```powershell
$python = 'python3'
$tools = '<that NDK>/shader-tools/linux-x86_64'
$x = 'tools/thor-npu/zerosr/tests/resolve'
$r = 'staging/resolve-replay'
New-Item -ItemType Directory -Force -Path $r | Out-Null
c++ -std=c++17 -O2 "$x/replay.cpp" -lvulkan -o "$r/replay.exe"
& $python -B "$x/check.py" "$r/base" --tools $tools
```

The check compiles 32 modules (10 four-phase, motion and Grid sources, 6 alternate resolves and
16 accumulator modules) with `glslc -O`, validates each module against Vulkan 1.0 and compares every word
with the embedded array. It also
compiles the test vertex shader. Use `--src` to point to a reference checkout. For an
intentional change, regenerate only the affected headers. For example, after editing
`jitter_sr.frag`, run these checks and review the resulting diff. For the accumulator shaders,
`../../temporal_bench/regen.sh SHADER_TOOLS TMP` updates all their headers.

```powershell
& $python -B "$x/check.py" "$r/test" --tools $tools --update jitter_sr.frag
& $python -B "$x/compare.py" "$r/replay.exe" "$r/base" "$r/test" --gpu 0
```

The matrix covers RGBA8, BGRA8, A2B10G10R10 and RGBA16F on even 1.5× and odd 2×
inputs. It requires identical raw bytes for every motion cell, the entire camera
result and every resolved pixel on that GPU. Each run also checks the 2×2 motion
reduction against NumPy. The independent reference allows one half-float spacing
and either adjacent two-bit alpha code for render-target conversion. The paired
byte check has no tolerance. An isolated motion cell on a gray image tests axial
dilation, including image corners, by reading the state tint away from rounding
ties. The matrix also covers a fixed stroke beside a phase-dependent line, each
same-phase pair, startup, offset sign, pan, disabled camera, threshold ramps, split
display and both residual layouts. The default run checks 304 cases and 2,927,520
output pixels.

With Khronos validation layers installed, include
`VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation` and
`VK_LAYER_ENABLES=VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT`
in the environment for correctness checks. Keep validation off for timing.

## Paired timing

Prepare two private sets of RGBA8 input files with no row padding. The first set
contains one four-frame RGSS cycle (`in_00.rgba` through `in_03.rgba`). Specify the
phase of its first member, for example `--history-start 3` for sequence 3, 0, 1, 2.
The second set contains eight consecutive moving frames. This fixture assigns them
RGSS offsets even when they came from video. Use it only to time shader paths and
compare implementations. It cannot establish temporal quality. The residual bytes
cycle from 0 through 255 to exercise a full-sized read without needing a model.

```powershell
& $python -B "$x/report.py" prepare "$r/720.bin" $cycle $motion --history-start 3 --rounds 64
& "$x/build_turnip.ps1" -Kit $privateKit -Output "$r/android"
```

The optional arm64 build (`build_turnip.ps1` takes the NDK from `ANDROID_HOME`) uses DroidDeck's Vulkan loader and existing adrenotools
objects in a locally prepared suite kit, with its `main_hook`, `hook_impl` and `kgsl_priority_hook` targets built. It stages a test executable and hooks
without connecting to a device. Supply the selected `libvulkan_freedreno.so`
in the staged `driver/` directory. The runner rejects a driver other than Turnip.
In a temporary test directory containing `replay`, `driver/`, `base/`, `test/` and
the input stream, run the following command. The desktop executable uses the same
arguments without `--turnip` and its path.

```sh
./replay --turnip "$PWD/driver/" --report 0 1280 720 1920 1080 rgba base test <720.bin >trial.log
```

Pass the log to `python -B report.py summary trial.log`. The summary rejects
camera differences, output differences and incomplete runs. Use
`--allow-output-changes` only for intentional quality experiments, then score
those changes against an independent reference.

The five cases are periodic with and without a residual, motion with and without
the global camera gate, and an unlocked spatial resolve. Each pair alternates
submission order within a single command buffer (AB, BA). GPU timestamps bracket
the shader passes. Upload and host readback are outside the interval. The summary
drops the first eight pairs and the last pair, where the outputs are copied back.
It reports per-path median and p95 microseconds and the median of paired percentage
changes. Negative values mean the second variant took less time. Queue contention,
live phase alignment, presentation and power need separate gameplay checks.

## Motion gather results

The half-resolution pass compares a 2×2 block across eight histories. The old loop
loaded four RGB texels from each history. Three component gathers read the same
texels in the same order for each component. All pair differences are calculated
before the reduction. Linear clamp sampling duplicates boundary texels on odd axes.
The compiled module uses only the basic SPIR-V `Shader` capability.

The change from the `bd253318` motion shader matched all 304 cases on RTX 5080,
Radeon integrated graphics and llvmpipe with synchronization validation. Extra
RGBA8 checks at single-row, single-column, 961×541, 1279×719 and 1281×721
dimensions also matched on both desktop GPUs.

On Thor, DroidDeck Turnip 1.7.0, 1280×720 to 1920×1080, 64 paired rounds per case,
the motion-only change produced identical outputs and camera values. The paired
percentage uses ratios from individual rounds, so it can differ from the ratio
of the two medians.

| Case | Previous median µs | Gather median µs | Paired change |
| --- | ---: | ---: | ---: |
| Repeated Gloomwood cycle | 1,590.31 | 1,340.78 | −15.70% |
| Same cycle without residual | 1,396.30 | 1,175.31 | −15.73% |
| F1 motion | 1,088.28 | 870.21 | −20.01% |
| F1 without camera gate | 1,415.99 | 1,199.27 | −15.30% |
| Spatial control | 234.69 | 234.74 | +0.02% |

The spatial control skips the motion pass. Reversing the test order preserved the
direction on the four temporal cases. A separate attempt to gather neighbors in the
final resolve changed 238 channel values by one level on Turnip with the camera
gate disabled. The final resolve retains its integer neighbor reads.

## Rolling motion history

Each half-resolution cell needs four differences between frames four steps
apart. At frame *t*, let D(*t*) be the largest RGB difference between H0 and H4
in that 2×2 block. The motion value is the maximum of D(*t*) through D(*t*−3).
A second color attachment saves D(*t*), D(*t*−1) and D(*t*−2) in RGB, using the
motion target's format. The next frame reads those three values and gathers
H0 through H4. This replaces nine RGB component gathers with one map fetch.
Contrast, cross-phase differences and brightness still come from current input.

Two maps alternate as source and destination. At RGBA8 their combined size is
1.76 MiB at 720p and 0.99 MiB at 540p before memory alignment. Temporal phase
lock triggers allocation. A cold frame calculates every pair from the eight
images. Reuse requires consecutive **displayed** frame numbers and ring positions.
This matters for delayed HTP output, which can be one source behind. A repeat
can keep its existing result. Losing lock invalidates the previous comparison,
and allocation failure keeps the single-target eight-frame shader in use.

The replay's `--rolling` option compares the original shader to the two-target
pass. Use the same compiled directory on both sides to isolate the motion change.
The second command below creates an odd-sized 64-frame stream for Android.

```powershell
& $python -B "$x/compare.py" "$r/replay.exe" "$r/test" "$r/test" --rolling
& $python -B "$x/report.py" walk "$r/walk.bin"
& $python -B "$x/report.py" prepare "$r/rolling.bin" $cycle $motion --history-start 3 --rounds 64 --rolling
```

```sh
./replay --turnip "$PWD/driver/" --report --rolling 0 127 71 192 108 rgba test test <walk.bin >walk.log
./replay --turnip "$PWD/driver/" --report --rolling 0 1280 720 1920 1080 rgba test test <rolling.bin >rolling.log
```

Check the logs with `report.py summary walk.log --walk` and
`report.py summary rolling.log --rolling`. The walk advances the map between
submissions. Independent timing cases reconstruct the prior map once before
the timer, then include both reads and writes in each timed resolve. The final
case forces a cold start in every round. In the request word, bit 30 links the
last submitted map and bit 29 forces a cold comparison. The flags are exclusive.

### Measurements

All 816 cases, including 432 linked submissions and 48 cold starts, matched
on RTX 5080, Radeon integrated graphics and llvmpipe. The [effects chain test](../../suite/host_chain.py)
also checked a skipped phase, repeated frames, two pending commands, and failures
creating the descriptor layout, second allocation or second framebuffer. The
normal and direct-R8 runs completed 209 and 309 frames under synchronization
validation.

The following medians are for the three shader passes on Thor with DroidDeck
Turnip 1.7.0, Standard resolve and 1080p output. Both shaders read the same
prepared residual. Every motion, camera and output value matched in the timed
and linked checks. The rolling module SHA-256 is
`9805f54c9910554e9cedff9b11529507549b8e3baeac98ce13a15b0fdf21cd47`.

| Input | Case | Eight-frame µs | Rolling µs | Paired change |
| --- | --- | ---: | ---: | ---: |
| 720p | Repeated cycle | 1,198.38 | 899.84 | −24.93% |
| 720p | Camera motion | 869.63 | 595.16 | −31.58% |
| 720p | Motion after reset | 871.67 | 675.78 | −22.38% |
| 720p | Spatial control | 234.74 | 234.63 | −0.04% |
| 540p | Repeated cycle | 840.37 | 659.58 | −21.53% |
| 540p | Camera motion | 663.96 | 493.91 | −25.59% |
| 540p | Motion after reset | 664.22 | 538.28 | −18.97% |
| 540p | Spatial control | 233.59 | 233.49 | −0.02% |

An additional offscreen integration run exercised Lite, Full, HTP alone
and paired generation at 540p and 720p. Both HTP paths also ran with Detail at
720p. The ten jitter profiles used the expected eight or nine source slots.
The two plain profiles skipped rolling motion. All twelve profiles reported
96 corrected frames in their measured windows. Paired jitter logged one skipped
fold including warmup per run. Display cadence and end-to-end power require
separate measurements.

## Temporal detail

This section concerns the four-phase resolve; the accumulator has no Detail variant.
This optional resolve is built from `jitter_sr.frag` with `JSR_TEMPORAL_DETAIL=1`.
It uses the same bindings and push constants as the standard resolve. Keep separate
SPIR-V modules. Testing both filters behind a uniform switch changed 1,551 output
channels by one level on the repeated 720p cycle with Turnip 1.7.0, even with the
option disabled. The separate build left the standard module as it was (27,700 bytes then).

The phase study showed that an
unchanging pixel beside a wire can flicker as the spatial filter draws from its
neighbors. The detail shader reads the phase response from the same five motion
samples used to check movement. When the neighborhood responds to jitter but stays
stable across cycles, the resolve uses more history. It fades the change out during
camera movement.

A fixed letter can share a 2×2 block with a slightly changing background. The
[stroke guard](#guard-comparison-on-thor) reduces the
extra history weight when contrast in that block substantially exceeds twice its
phase variation. A stronger response in any of the four neighboring blocks can
restore the weight. This distinction keeps a thin wire against the sky from
triggering the same response as a letter.

Where history still contributes, a fixed center with high spatial contrast narrows
the filter and reduces the sampling offsets by up to 75%. Moving surfaces retain
the full current phase. This guard uses the existing five motion samples.

During fast turns the resolve uses only the current color frame. A fixed stroke
can still move if another pixel in its 2×2 cell sees a changing background.
The [camera guard](turns.md) reduces the offset on isolated strokes with high
contrast and small changes across phases and cycles. It reads up to four
neighboring motion cells, with no extra bindings or passes. Standard remains
the default.

### Reproduction

Use the same build as above. `--update jitter_sr.frag` rebuilds the standard, detail,
spatial and direct-cell headers together. To compare the two paths from one checkout, run these
commands without `--update`.

```powershell
& $python -B "$x/check.py" "$r/standard" --tools $tools
& $python -B "$x/check.py" "$r/detail" --tools $tools --detail
& $python -B "$x/compare.py" "$r/replay.exe" "$r/standard" "$r/detail" --detail
& $python -B "$x/strokes.py" "$r/replay.exe" "$r/standard" "$r/detail"
& $python -B "$x/turn.py" "$r/replay.exe" "$r/standard" "$r/detail"
```

The detail test checks exact motion cells, camera outputs, spatial startup,
fixed images and the spatial half of the split display. On a full camera turn
only pixels in eligible cells may differ. The static thin-line cycle must
have less inter-phase RGB variation in every tested format.
`strokes.py` holds bright and dark strokes fixed on a background that changes by
six levels. The selected stroke pixels must match Standard. A second sequence
adds a stronger phase response in the adjacent block. The same locations must
then admit history. `turn.py` tests fixed and changing glyphs, the transition
between camera paths and moving patterns that can resemble fixed text.
All three tests run without game data.

The 304-case detail matrix, 64 stroke cases and 32 camera cases passed on
RTX 5080, Radeon integrated graphics and llvmpipe with synchronization
validation. The original detail module fails the first stroke case on RTX 5080
with 1,080 changed RGB channels.

For the 41-case phase test, build the standard reference from the current headers.
For the alternate build place the two lines below in a scratch `jitter_sr_frag.h`
and put that include directory first when compiling `phase.cpp`. Follow the phase
study's instructions for the remaining arguments and input directories. Its
historical audit requires unchanged pixels on every camera turn. See the
[updated comparison](turns.md#desktop-comparison-with-earlier-detail) for
the four intentional differences.

```c
#define jitter_detail_code jitter_sr_code
#include "jitter_detail_frag.h"
```

### Guard comparison on Thor

This earlier test measured the stationary stroke guard before the camera change.
The three columns use identical source frames, a shared Grid Lite correction,
camera decision and motion history. Previous Detail is the original optional
shader. Detail includes the stroke guard. All three use four-phase RGSS.
The offscreen run used Adreno 740 and Turnip Mesa `d3833b65ac` at 1920×1080
output. Each input size contributed 116 source frames. Higher wire PSNR is
better. Lower mean absolute error (MAE) and smaller RGB jumps are better.

| Measure | Standard | Previous Detail | Detail |
| --- | ---: | ---: | ---: |
| 540p wire PSNR in dB | 18.543 | 18.850 | 18.850 |
| 540p wire jump | 3.585 | 0.295 | 0.295 |
| 720p wire PSNR in dB | 18.786 | 19.685 | 19.685 |
| 720p wire jump | 6.505 | 0.350 | 0.350 |
| 540p lettering MAE | 14.920 | 15.225 | 14.976 |
| 540p lettering jump | 0.680 | 1.109 | 0.701 |
| 720p lettering MAE | 7.354 | 7.532 | 7.326 |
| 720p lettering jump | 0.673 | 0.980 | 0.686 |

The held-out lettering test (`detail/qualify.py` in the phase study)
uses six native overlays on four backgrounds per scale. It approximates coverage
from the difference between inked and clean images. Error measures how close
the reconstructed difference is to the native 1080p difference. Jump measures
the change in that error between phases. Values are RGB levels out of 255.

Across 48 labels, the guard reduced MAE in 36, tied in eight and increased it in
four by up to 0.041. Jump fell in 39 and tied in nine. Standard still had the
lowest average lettering error at 540p. In a separate OpenMW trajectory, the
largest change in regional RMS error against Previous Detail was below 0.001
levels on two subsampled patches. Full-frame bytes matched in all 98 startup
and 28 fully camera-gated frames across the test set.

Separate GPU timestamp runs used the paired timing method above. On a repeated
720p capture with a synthetic residual, Previous Detail took 1,222.76 µs and
Detail took 1,234.17 µs (+1.02% paired). Reversing the order added 12.04 µs.
On the 540p wire cycle the paired increases were 1.35% and 1.22% in opposite
orders. These timings exclude Grid inference, game load and presentation.
The quality fixtures do not exercise live phase delivery or the HTP service.

| Resolve module | SHA-256 of SPIR-V |
| --- | --- |
| Standard | `e27f7809b5519bd0388af0aa8f6f6dbca5203c3ce686c08bc44cad04475b240e` |
| Previous Detail | `e0bbaa2b4f6479591433bb03fa8fac174d16c6b50cec221a2347f75c6bd1b391` |
| Detail | `314347009f516aa8ac224456cc041e0802b5ec7d4dbd3a55ca08bc757fa6729b` |

### Results on RTX 5080

Before the camera change all 41 cases passed the original phase audit. The
reference render uses a separate 4K sample reduced to 1080p. Wire PSNR is higher when reconstruction
is closer to that reference. Jump is the RMS difference between consecutive phases
in RGB levels out of 255. The UI rows use recomposited overlays on synthetic
scenery and measure RGB mean absolute error (MAE). Lower jump and MAE are better.

| Grid Lite to 1080p | 540p standard → detail | 720p standard → detail |
| --- | ---: | ---: |
| Stationary wires, dB | 18.537 → 18.840 | 18.783 → 19.679 |
| Wire crop jump | 3.568 → 0.289 | 6.502 → 0.346 |
| Solid digits MAE | 19.439 → 17.769 | 15.155 → 14.037 |
| Translucent digits MAE | 13.909 → 12.767 | 11.246 → 10.029 |
| Fixed compass MAE | 20.275 → 20.229 | 12.615 → 12.350 |
| Counter MAE | 15.983 → 15.887 | 10.867 → 10.401 |

On the repeated four-frame Gloomwood capture the full-image jump fell from 1.289
to 0.325. That test measures phase sensitivity of a still view. There is no native
reference for the capture. The earlier shader retained the standard outputs
during pans and cuts.

A separate test uses the paired native UI archives to estimate opacity. It recomposes
six overlays on the rendered still world with no residual. Fixed runs use frame 5.
Changing runs use all 24 captured masks and score 17 outputs after lock. The
evaluation covers the union of ink pixels with a two-pixel border. Jump is measured
on **signed error** to account for changes to the target. The glyph colors and
opacity estimates are proxies. They cannot predict visual quality in a live game.

```powershell
& $python -B "$x/ink.py" "$r/replay.exe" "$r/standard" "$r/detail" $renders $glyphs
```

With the `monoD` archive at 720p, changing caption MAE fell from 1.810 to
1.752 and changing tally MAE fell from 3.011 to 2.970. The fixed compass on this
background went from 6.971 to 6.978 at 720p and 15.234 to 15.230 at 540p.
Its 720p jump fell from 0.541 to 0.075. Keep Detail opt-in while checking
other games and phase alignment.

## Spatial resolve

Build `jitter_sr.frag` with `JSR_SPATIAL_ONLY=1` for unlocked input. This keeps the
same Catmull-Rom samples and optional R8 correction. The compiled shader only
reads the current color at binding 0 and the residual at binding 4. Use the same
descriptor layout as the temporal variants. A locked frame still requires one of
the full resolves.

```powershell
& $python -B "$x/check.py" "$r/spatial" --tools $tools --spatial
& $python -B "$x/compare.py" "$r/replay.exe" "$r/standard" "$r/spatial" --spatial
```

The test forces all 304 cases through the unlocked path. The specialized and
standard modules matched byte for byte on both desktop GPUs and llvmpipe with
synchronization validation. On Thor with DroidDeck Turnip 1.7.0 the unlocked
720p to 1080p case went from 234.69 to 215.62 µs (−8.26% paired) with unchanged
output. Reversing the order measured 215.83 and 234.63 µs. When using the mixed
five-case stream with a spatial-only candidate, only the final case is meaningful.

## Grid20 compute head

The 2× model reads a 3×3 feature patch and produces four residuals. The compute
shader now uses fixed tap and weight indices. Direct fetches replaced the shared
tile and workgroup barrier for this patch size. The 1.5× head has 16 input taps
and nine phases. It retains its shared tile. This change does not affect HTP.

These are isolated GPU kernel timings on Thor at 960×540 to 1920×1080. The
measurements start with a resident source and stop after writing the R8 output.
They exclude the final color resolve, compositor, game and presentation.
Each measurement used 64 alternating A/B pairs. The table reports the median
microseconds for the Grid stages together and the median paired change.

| DroidDeck Turnip | Lite previous → new | Lite change | Full previous → new | Full change |
| --- | ---: | ---: | ---: | ---: |
| 1.2.0-thor | 917.34 → 704.43 | −23.21% | 1,490.00 → 1,276.82 | −14.11% |
| 1.6.0 | 918.28 → 703.49 | −23.38% | 1,494.17 → 1,278.85 | −14.11% |
| 1.7.0 | 919.64 → 704.69 | −23.30% | 1,499.27 → 1,285.57 | −14.20% |

The head alone went from 504.48 to 289.69 µs in the 1.7.0 Lite run. All 2,073,600
output bytes matched on each driver, in both run orders and both models. The same
comparison passed on 18 inputs per model on RTX 5080 and Radeon integrated graphics,
including a turn, boundary pixels, flat colors, random noise and a checkerboard.
Both models passed Vulkan synchronization validation on llvmpipe. The full phase
test also reproduced all 41 reference hashes on the RTX 5080.

The Turnip test used the first frame of `clip_still_540_rgss4/input.rgba`.
The output hash is the unsigned 64-bit recurrence `h = h * 31 + byte`, starting
at zero. SHA-256 identifies the input and SPIR-V modules.

| Artifact | Hash |
| --- | --- |
| Input RGBA8 | `dcbbd83be6b37805525d697969f14cb53f71a399b4af384e9a90474342d72031` |
| Previous head | `5c8d3ddace5afa965f3518dd3a83bce497bf8b2678fe0b966c247085a660a28e` |
| New head | `cafdbde87373185c4524170742770852179ec27ff6fe419eda9682ea660abddf` |
| Lite R8, both heads | `3b5fdd6077dfe9b1` |
| Full R8, both heads | `047509aa3855df4b` |

## Direct HTP cell reads

This option is for replay builds only. The Android product uses the normal
image path. Replay supports 1280×720 and 960×540 input with a 1920×1080
target. The HTP service can return a grid of cells instead of scanlines.
Each cell holds either 3×3 or 4×4 output bytes. The normal client rearranges
these bytes into scanlines and copies them into an R8 image. With
`ZERO_HTP_DIRECT_R8=1`, the replay client copies whole cells into a coherent Vulkan
buffer. The final shader looks up the matching byte using a uniform R8 texel
buffer at set 1, binding 0. The service still owns its own memory.

The input fence must precede the worker's write, and a repeat must keep the
same correction while it waits for a later frame. Each output slot has a
separate view and descriptor. The worker checks the last ticket that read
the slot before reusing it. Linear service replies and unsupported buffer
views use the existing image path. A missed correction leaves that display
source uncorrected even when a late answer arrives during a pause.

`JSR_HTP_CELLS` builds the spatial, temporal and detail versions from the
same GLSL. When added, the three variants totalled 68,080 bytes of SPIR-V and
the ten normal modules were unchanged. Run `check.py` as above to check all embedded modules.
The direct variants need a matching compositor with two descriptor sets.
Use the [full effects replay](../../suite/host_chain.py) on a patched DD tree
with Linux Vulkan, llvmpipe and synchronization validation.

```sh
python3 -B suite/host_chain.py "$DD" -I "$INC" --cc clang-18 --direct-r8
```

The replay substitutes known corrections for a running NPU service. It
compares every output pixel against an independently indexed pattern.
It also checks ordinary image replies, reduced feature limits and failures
in buffer allocation, mapping, view, pool and pipeline layout creation. A failed
allocation can leave a non-null output handle. The test requires cleanup to
ignore that handle. Two queued submissions wait on separate Vulkan events.
Publishing a new result between their completions must preserve the earlier
frame on a repeat and leave
an already recorded miss unchanged. The test switches Detail while locked.
A separate pairing test refuses the simulated FG worker before and after startup.
In both cases the compositor skips input folding and shows the current image.

### Thor replay measurements

DroidDeck Turnip 1.7.0, 1080p output, 60 Hz source pacing. The measured
prototype used spatial and Standard temporal resolves. It predates the latest
Detail guard. After the guard change, the direct and image outputs matched
across 60 full-resolution comparisons on RTX 5080 and Radeon integrated
graphics, including guarded Detail. The combined direct-cell and guarded
Detail variant still needs a device run.

Times are medians in milliseconds from recording to readback, including
the FG worker where
applicable. They omit the game and presentation. The 32-input runs reversed
the order of the two builds and retained a 12-frame window. The 96-input runs
kept one output per role. Only the longer runs included a four-phase timing
fixture. Its phase records are synthetic and do not measure visual quality.

| Input and path | 96 inputs, image → cells | 32 inputs, image → cells |
| --- | ---: | ---: |
| 720p SR | 1.515 → 1.436 | 1.490 → 1.423 |
| 720p SR + FG | 19.221 → 19.088 | 19.361 → 19.024 |
| 720p SR + FG with phases | 20.112 → 20.137 | — |
| 540p SR | 1.377 → 1.320 | 1.381 → 1.364 |
| 540p SR + FG | 18.966 → 18.910 | 19.014 → 18.882 |
| 540p SR + FG with phases | 19.608 → 19.660 | — |

All 82 retained comparisons matched byte for byte. The logs recorded zero
slot conflicts and zero queue drains. At 720p the 96-pair spatial run used
95 corrections with the image path and 94 with direct cells. The four-phase
run used 91 and 92 respectively. Every other run used a correction on every
measured source. The small paired differences and mixed tail latencies
support testing this as an option. They do not establish a frame-rate gain.
