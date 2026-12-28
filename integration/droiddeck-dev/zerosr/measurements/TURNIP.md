# Turnip replay on AYN Thor

## Paired accumulator replay

The private harness now measures 60→120, 40→120 and 30→120 at 1280×720
or 1920×1080. It records all requested substeps. Neuron+ stays on the
NPU throughout. Select GPU continuous SR with `gpu` or NPU SR with
`normal`, `early`, `current` or `parallel`. The latter use the app's
fixed or continuous Grid contract by default. For a separate experiment,
add `--knots` with Normal or Early. This stages side 7 and prints the
`npuknots` or `npuknotsj` profile. The worker supplies an RGBA texel
per input pixel, including at the fixed ratios. The harness checks the
allocated dimensions, the absence of a same-source timeline, use of
the continuous resolve for jitter and a matching completion count.
It checks the source of every correction separately. Treat a missing
reply as a miss even when the picture arrived at the expected time.
Use the same SR worker as the app and keep the client and frame
generator in their original processes.
The new command is separate from the old 60j timing fixture below.

Use the existing [private launch precautions](PAIR.md). Build with
`suite/build_turnip.ps1` and stage the reviewed Turnip library and hooks
in `driver/`, the matching owner in `neuron_fg/owner720` or
`neuron_fg/owner1080` and its skel in the matching height directory.
Keep the SR worker, libraries and contexts in `npu_sr/`. For each run,
prepare 16–128 rendered sources at 120 divided by the multiplier in
frames per second. Render a fresh centered control with pattern=off.
With jitter, use pattern=rgss and whole cycles starting at phase zero.
The labels must describe the supplied pixels. The checker catches
inconsistent labels but cannot infer the projection from raw bytes.

```sh
# On the host, using a fresh destination
python3 suite/pair_input.py "$clip" "$input" --size 1280x720 --height 1080 \
  --multiplier 3 --schedule parallel --jitter
# In the isolated working directory with the prepared input and workers
sha256sum -c INPUT.sha256 && : >ledger.bin && : >skip.state &&
  timeout 45 ./turnip_replay 24 240 npuj 1280x720 pair=1080x3 >out 2>log
# On the host after retrieval
python3 suite/pair_delivery.py out
python3 suite/test_pair_delivery.py
```

Use the command printed by the preparer for the actual input count.
The example assumes 24 frames. Save stdout, stderr, both manifests,
settings and the images for B on the final measured pair and each
preceding interpolated phase. Use a fresh output directory and check
the retained source, phase count and correction status before comparing.
Each repeated input cycle can introduce a real
edit. Input wraps and source-ID gaps are distinct events.

For a sustained run, replace the second count (240) with the number
of measured source pairs. At most 18,000 output slots fit in the trace,
or 150 seconds at nominal cadence, plus 32 warmup pairs. For 121 seconds
use 7,260 at ×2, 4,840 at ×3 or 3,630 at ×4. Increase the shell timeout
to 201 seconds and the host timeout past that. Rebuild both launchers
with the updated `private_child.hpp`. The old 50 second child alarm
survives exec and kills both healthy workers with SIGALRM even when
the shell timeout is longer. The paired launcher now adds the measured
duration to that allowance. For example,

```sh
timeout 201 ./turnip_replay 24 4840 npuj 1280x720 pair=1080x3 >out 2>log
```

Check the device and its thermal sensors during the run. Keep the
warmup and the input wrap positions in the raw trace. Separate first
use from steady operation and report misses on wrap frames explicitly.
Repeated short clips provide a load test and expose cuts. They do not
measure sustained gameplay or display timing.

The validator cross-checks three counters. Worker pair IDs number
submissions, SR tickets can advance at invalidation, and the real
image may lag the incoming source by one. Correction counts come from
the applied residual and a worker receipt for that exact source.
Eligibility covers every measured SR display on the NPU route. GPU SR
has no HTP eligibility. The 32 warm-up sources stay in the trace and
have their own maximum latency. GPU timestamps span execution on the
device, including any split-submit gap. Output timing includes readback
of the real image and all generated pictures. The HVX call includes
transport. HTP execution time excludes transfers. Image age is the time
from the scheduled input of the displayed real source to readback.
The two-period count is a diagnostic for the two-input queue. This
offscreen test neither presents those pictures nor measures scanout.

## Pipeline cache trial · 2026-12-27

`pipeline_cache=1` opts in for this process. For a private Turnip replay
create `cache/` with mode 0700 in the isolated working directory, then use
the same directory for the second process. The app uses its private Zero
directory. The cache is `zerosr-pipelines-v1.bin` in that directory.
The Vulkan header, device, driver, ABI, size and payload fingerprint must
match. An unreadable, truncated or incompatible file is a cache miss.
Use only the compositor's own data. The fingerprint detects corruption
and cannot authenticate a cache from another source.

### Saving SR pipelines during play · 2026-12-28

The default remains off. With `pipeline_cache=1`, the compositor checkpoints
the shared cache after recording a frame that built SR pipelines. This includes
single-target spatial, jitter and R8 passes along with compute and multi-target
passes. The render thread asks Vulkan for one complete snapshot per batch.
A file worker fingerprints and replaces the file atomically. Only the newest
pending snapshot waits behind an active write. An ordinary steady frame
performs no cache query or file operation. Clean teardown joins the worker
and still saves the final cache. The separate `pipeline_cache=fg` policy is
unchanged.

In a default build each mode must run to populate its shader family. When
comparing ordinary and post motion, let each mode reacquire lock and draw
before collecting steady timings. An interruption can leave only the last
completed checkpoint. A fresh installation, an isolated directory or an
incompatible driver starts cold. Cache data stays private to the installation.
A driver accepting the bytes gives no assurance that a particular pipeline
is warm. Check actual creation and frame-recording times across fresh
processes with the same driver and shader builds.

### Separate shared caches for the two tested drivers

For a private Android build, set `ZERO_SR_DRIVER_CACHE=1` for both
Dev and Lab. This adds `JSR_POST_DRIVER_CACHE` to their generated
`zero_app_config.h`. The equivalent switch for `suite/build_overlay.ps1`
is `-SrDriverCache`. Check `srDriverCache` in each native receipt.
The option does not enable caching in the user's settings.

`JSR_POST_DRIVER_CACHE=1` changes only the opt-in `pipeline_cache=1`
path. A build without this flag still uses the original file. The
GPU-only `pipeline_cache=fg` policy keeps its existing folders. All
effects in a process continue to share one Vulkan cache on one device.

| Physical device name | Driver ID and version | Private file |
|---|---|---|
| Adreno (TM) 740 | 8 / 2150252597 | `zerosr-pipelines-system-v1.bin` |
| Turnip Adreno (TM) 740 | 18 / 109457507 | `zerosr-pipelines-turnip-v1.bin` |

The renderer also requires Vulkan 1.2, Qualcomm vendor ID, a nonzero
device ID and a nonempty pipeline UUID. An unknown combination skips
caching. The app never changes the selected driver. Each file holds
at most 4 MiB of driver data plus the 24-byte application header.

Only a missing driver file can use `zerosr-pipelines-v1.bin` as a
starting point. Both paths check the same ownership, link count, mode,
header, ABI, driver, vendor, device, UUID, size and payload integrity.
An incompatible or corrupted driver file starts empty. The next
successful checkpoint or clean save atomically updates that driver's
file even if migration added no new bytes. The original file remains
available to an older build.

`python3 tests/native/driver_cache_test.py` exercises both drivers,
legacy migration, interrupted and overlapping writes, owner and
identity mismatches, failed saves, and the separate GPU-only files.

### Optional deferred four-phase fallback

Set `ZERO_SR_LAZY_FALLBACK=1` on both Android builds or pass
`-SrLazyFallback` to each private overlay build. This adds
`JSR_POST_LAZY_FALLBACK` to the same header. The native receipt
records `srLazyFallback`. Lab checks both startup choices and the
header hashes for its own and the standalone app's storage roots.
The two options are independent. Leave either setting unset or use
`0` to omit its definition and receipt key on a fresh build.
Run `python3 tests/native/startup_test.py` to check all eight app
and option combinations and rejection by the original archive builder.

Build with `JSR_POST_LAZY_FALLBACK=1` to postpone the four-phase
resolve, motion and camera programs when the GPU accumulator can
use labelled `grid=any` input. This option is independent of the
application cache, layout and preparation flags. It is off by default.
It requires temporal accumulation, normal four-phase projection,
`verify_jitter=1`, automatic Y correction and no lag. The same phase
probe and approval checks still gate every temporal draw.

The first approved draw still builds the requested accumulator in
the foreground. If allocation or a busy target blocks that route, a
complete history can use the older four-phase resolve. That draw
may need to build all three programs. A failed build or incomplete
fallback history keeps the draw spatial. Direct, resident and NPU
routes retain their existing startup behavior. No worker starts as
a result of this flag.

Run `python3 tests/native/lazy_fallback_test.py` with a host C
compiler to check admission, rejected pipelines, lost labels,
busy targets and resumption with both layout settings.

### Optional layout compatibility trial

The build flag `JSR_POST_SHARED_LAYOUT=1` is off by default. In an eligible
continuous temporal pass with `pipeline_cache=1` and a live shared cache,
it gives ordinary accumulation the same 13-binding descriptor layout as
post motion. The first ten inputs keep their positions. The last three
repeat the first valid image. Ordinary draws still use the original shader,
targets and history. This lets a driver reuse common pipelines when switching
modes. The motion-specific shaders may still need compilation.

The trial requires both additional descriptor sets to be available.
It does not apply to direct-cell SR, a resident resolve, an unverified
projection, the FG-only cache or a disabled cache. A rejected expanded
layout or a failed allocation falls back to ten bindings without restarting a
worker. A resize retains that fallback. A mode change waits for the current
frame-generation work to settle before replacing the program.

Run `python3 tests/native/acc_layout_test.py` with host Vulkan headers
to check the two build settings, descriptor writes, fallback and occupied
display targets without a GPU.

### Optional preparation of the other mode

For builds with a compositor-owned application cache, set both
`JSR_POST_SHARED_LAYOUT=1` and `JSR_POST_PREPARE=1` at compilation and
use `pipeline_cache=1` at runtime. Both build flags default to off.
The first eligible continuous draw starts one low-priority CPU worker.
It gets a private copy of the cache and duplicate Vulkan objects. It
prepares registration, pin, half, decide and post resolve for a switch
to motion, or just half when starting in motion. It has no frame inputs
and submits no GPU work.

The renderer polls for completion and merges a full result into the same
live cache before using the existing checkpoint writer. An early switch
cancels remaining work and follows normal foreground creation. A failed
attempt stays off for that cache lifetime, including resizes. The ordinary
ten-binding fallback, disabled cache and FG-only cache start no worker.

Allow lead time and CPU headroom. This does not shorten the first cold
draw. An in-progress driver call cannot be interrupted. Renderer teardown
can wait for it, including when a target format change rebuilds the chain.
Rebuild with `JSR_POST_PREPARE` unset to keep the shared layout alone.
The existing cache remains usable.

Run `python3 tests/native/post_prepare_test.py` with a C compiler and
Vulkan headers to check allocation and dispatch failures, cancellation
during every preparation stage, cache ownership changes and shutdown.

### Original teardown-only measurements

Measured on Adreno 740, DD-Turnip 1.9.0. The fixed-overlay forest walk
ran at 60→120 with 1280×720 RGSS4 input, 1920×1080 output and Neuron+
mode 70. Each process measured 120 pairs after 32 warm-up inputs.
The times below are the slowest **warm-up** input to finish readback,
excluding process and device opening.

| SR route | Empty cache | Next two processes | Saved bytes |
| --- | ---: | ---: | ---: |
| GPU continuous | 1,394 ms | 235 and 293 ms | 363,317 |
| NPU Early | 1,267 ms | 77 and 77 ms | 282,413 |

The GPU route without caching took 1,395 ms. Replacing the file with four
invalid bytes took 1,367 ms and replaced it after the run. These three
cold starts produced identical retained pictures. Warm starts matched
each other. The cold and warm groups differed because the long stall
breaks the label sequence. The retained real pictures differed by 0.045
RGB levels on average, up to 65 in one channel. A control inserted
`if (i == 8) usleep(660000);` immediately before the replay loop's
`const double now=tick();` so both groups crossed the same reset.
Both the final source and the generated image then matched byte for byte
on each route. All 13 runs generated 120/120 midpoints. Early corrected
120/120 on each run. See the [binary and image hashes](evidence/turnip/pipeline-cache.json).

## Legacy fixtures

**17–18 December 2026 UTC · 540p and 720p → 1080p · one midpoint per pair**

These replays predate the [accumulator](../temporal_bench/README.md), the default since
2026-12-21. These older driver versions describe the archived runs only.

Use **Neuron Light** for the most headroom or **Neuron** for Grid Lite detail.
Both generate frames on Hexagon. Choose **Paired** for experiments that move
the spatial CNN onto Hexagon as well. It can sustain a short 60 Hz input
replay on this Thor, with one additional input interval of latency. It needs
paced input. An unconstrained producer can starve the spatial path completely.

These are measurements on the Adreno 740 and Hexagon v73. The test ends
at readback of the real picture and midpoint. A display would need to present
those pictures 8.33 ms apart. The test has no Android display, game workload,
input devices, Wayland buffer acquisition or presenter.

## Image quality on consecutive frames

We used twelve consecutive pairs from the same F1 clip at 140 seconds,
with injection off. The table shows pooled RGB PSNR in dB relative to the
120 Hz recording. Higher is better. Each source is an even-numbered frame
reduced to the input size. Its midpoint should match the odd frame *before*
it. "Base" uses the spatial resolve without a neural correction.

| Input | Upscaling | Generation | Real | Midpoint | RGB change error |
|---|---|---|---:|---:|---:|
| 720p | Base | Neuron+ 70 | 28.97 | 25.01 | 7.05 |
| 720p | Grid Lite | Neuron+ 70 | 29.72 | 25.18 | 6.89 |
| 720p | NPU | Neuron+ 69 | 30.14 | 25.14 | 6.89 |
| 720p | NPU | Neuron+ 70 | 30.14 | 25.28 | 6.82 |
| 720p | Grid Full | Off | 30.19 | — | — |
| 540p | Base | Neuron+ 70 | 26.50 | 24.20 | 7.82 |
| 540p | Grid Lite | Neuron+ 70 | 27.12 | 24.43 | 7.61 |
| 540p | NPU | Neuron+ 69 | 28.03 | 24.67 | 7.43 |
| 540p | NPU | Neuron+ 70 | 28.03 | 24.77 | 7.37 |
| 540p | Grid Full | Off | 27.23 | — | — |

RGB change error measures how closely the change from each picture to
the next follows the reference. It is the mean absolute difference between
those changes, in 8-bit levels, over 23 transitions. Lower is better.
Direct Grid Full runs have no midpoints so their transitions cover a different
interval. The [measurements](evidence/turnip/f1-window.json) include the
60 Hz numbers separately. All 216 retained pictures were closer to their
intended reference than either immediate neighbor by mean absolute RGB error.
All requested corrections arrived within the sampled windows.

The 2× NPU model gained 0.80 dB over Grid Full on this segment. At 1.5× the
two were within 0.05 dB. The paired runs favor mode 70 here. This short
moving clip tests timing alignment and reconstruction on compressed
footage. It cannot establish HUD quality, temporal reconstruction from a
jittered camera, game performance or display cadence. The test used the
earlier 2× Grid head. The newer shader has a separate GPU kernel benchmark.

To reproduce, use `video_input.py --height 540` or `--height 720` with
`--start 140 --frames 32`. Supply `-Sequence -Height 540` or
`-Sequence -Height 720`, `-Frames 32 -Runs 32 -Turnip 1.7.0` and
`-Cases 'npu60,lite60,off60,npu60m69,srfull60'` to the isolated runner.
Use `turnip_metrics.py DIRECTORY --reference PATH` with that extraction's
`reference.rgba`. The readback slots retain inputs 12 through 23 before
writing them to disk at the end. The runner rejects synthetic phase records
in this mode. Quality runs reserve extra readback memory and should be
kept separate from timing comparisons. Input hashes in the measurements
cover the concatenated lowercase SHA-256 digests in filename order.

## Source alignment

The spatial network produces a luma correction for one specific input. A
result can be recent and still belong to the wrong edge on a moving car.
On the [earlier compositor](evidence/turnip/baseline.txt), all 64 measured
resolves used a correction from two inputs earlier.

The paired queue now handles three real pictures at once.

| Operation during input C | Picture |
|---|---|
| Copy into history, record the luma fold | C |
| Select the color, phase, matching correction and, with `tsr=0`, motion window and camera gate | B |
| Send reconstructed B to Neuron+ and retain it for display | B |
| Wait for the submitted input fence on a worker, then run HTP | C |
| Unpack the correction into a private staging slot while HVX runs | C |
| Generate the midpoint | A → B |

The ninth history image holds C while the eight-image history keeps B and,
for `tsr=0`, its earlier samples. At 60 Hz,
B is already 16.67 ms old when input C arrives. That delay is **in addition**
to processing and presentation. A repeat keeps the same history position.
A discontinuity restarts the sequence. The first picture can appear twice
during priming. The generator skips duplicates and nonadjacent sources.

Each queued fold has a ticket and capture time. Only a matching, completed
result younger than 100 ms can be applied. A missing correction leaves the
temporal and base spatial resolve intact. A failed generation gets no
midpoint. Neither operation silently switches to a GPU estimator.
The ticket covers compositor input through reconstruction. The association
between the game's phase record and the arriving Wayland surface is still
inferred from the phase ledger.

### Direct presentation

The newer direct path follows the same B/C schedule with frame generation
off or GPU ZeroFG selected. After the presenter's regular fence succeeds,
the worker reads C directly from its reserved slot. Abandoning a command
buffer invalidates its ticket. The optional 12 ms wait applies only if B
is still in flight. A repeat preserves the previous decision even when
the worker has since finished another job.

For an SR-only comparison use `-Cases 'sroff60,srlite60,srfull60,srnpu60,srnpuwait60'`.
Add `srnpu60j` to check source, phase and history alignment with a test
ledger. Each direct replay reads back one real picture. The measurements
below used the paired queue and predate this direct-path change.

The HTP client can request tiled output through a reserved protocol field.
When the service acknowledges the layout, the worker releases the DSP lock
after inference and unpacks directly into the transfer buffer. Old clients
and daemons can still exchange linear rows. This overlaps CPU work with HVX.
The HTP and HVX calls still take turns on Hexagon. The compositor avoids
the per-input device idle, keeps the input fence, and still waits before
resource destruction. A nonblocking fence check protects TAA probe reads.

## Serial cost on Turnip 1.7.0

Same 32-input F1 loop from 140 seconds, same four-worker mode 70, no
injected offsets, one input in flight. All times in milliseconds. The
baseline used 16 warm-up inputs and the revision used 32. These were
separate runs with normal device clocks.

| Revision | Pairs | Record median | Pair median | Pair p95 | Queue drains during sampling |
|---|---:|---:|---:|---:|---:|
| Previous compositor | 64 | 10.69 | 28.21 | 31.08 | 64 |
| [Fenced and aligned](evidence/turnip/stress-1.7.0-npu.txt) | 256 | 0.30 | 18.55 | 19.69 | 0 |

The previous drain itself took 0.041 ms at the median. Most of the saving
was in command recording, which previously read the host-visible fold and
copied it on the render thread. Turnip exposed CPU-cached coherent memory
on all three builds. The worker now reads that buffer directly. This
comparison combines several changes and cannot isolate each one's effect.

On the longer 128-input fixture, one-at-a-time medians were **11.04 ms**
with the residual off, **12.85 ms** with Grid Lite and **18.84 ms** paired.
Paired needs overlap to approach the 16.67 ms per-pair throughput target.

## Paced two-input queue

For each case the host read 128 real inputs from a 120 Hz SDR F1 recording,
using alternate pictures. It warmed up on 32 and measured the next 96
without a loop boundary. It admitted inputs on a 60 Hz clock, queued a
second input before collecting the first, and read both 1080p outputs
back from Vulkan. Pair interval is the gap between consecutive readback
completions. The due column measures scheduled input time to readback,
including backlog. It excludes the extra B → C interval above. The
queue policy deliberately holds even a fast result until the next
submission, so use the serial tests to compare individual path costs.

| Turnip | Mesa revision | Paired corrections | Interval median | Interval p95 | Due to readback p95 | Grid Lite interval p95 | Light interval p95 |
|---|---|---:|---:|---:|---:|---:|---:|
| [1.2.0-thor](evidence/turnip/f1-1.2.0-thor-npu60j.txt) | 8f10654105 | 94/96 | 16.67 | 17.50 | 27.04 | 17.05 | 17.51 |
| [1.6.0](evidence/turnip/f1-1.6.0-npu60j.txt) | dbfb907dbf | 96/96 | 16.64 | 17.29 | 28.03 | 17.52 | 17.50 |
| [1.7.0](evidence/turnip/f1-1.7.0-npu60j.txt) | d3833b65ac | 96/96 | 16.62 | 17.67 | 22.58 | 16.96 | 17.41 |

The table uses a scripted phase ledger to exercise the motion and camera
passes. The recording has no injected jitter. These runs establish cost
and source bookkeeping only. With the ledger absent, all three builds
applied 96/96 corrections. The short windows give little evidence for a
driver ranking. The test checks the copied driver hash and requires
Vulkan to report Mesa Turnip. A failed loader attempt selected the
system driver and was excluded.

## Quality checks and overload

* **Real jitter.** Four consecutive 720p Gloomwood captures (1519–1522)
  contain actual RGSS4 offsets. We replayed them in phase order 0, 1, 2, 3
  with fresh ledger times. The detector measured 0.926 of the intended
  shift on all three spatial paths, with two positive votes each.
  [Paired](evidence/turnip/gloom-1.7.0-npu60j.txt) applied 96/96 corrections.
  Repeating this quartet does not test a moving camera or live injection.
* **Motion.** On F1 without the ledger, the saved real picture matches
  reference 30 at 30.22 dB RGB PSNR. The generated midpoint matches
  withheld reference 29 at 24.70 dB. Either neighbor scores below 20 dB
  in both checks. The two output hashes agree across all three drivers.
  Grid Lite scored 29.81 and 24.57 dB, Light 29.05 and 24.46 dB.
  This is a one-pair check for a frame slip. It cannot rank image quality.
* **Discontinuities.** After a missed correction, if less than about 7 ms
  of a 16.67 ms input period remains at the fence, the worker can skip one
  HTP request to recover. It retries on the next eligible source. On the
  [32-input loop](evidence/turnip/stress-1.7.0-npu60j.txt) mode 70 used
  250/256 corrections, with all six misses shortly after wraps. The longest
  readback interval was 25.14 ms. Mode 69 used 243/256. Keep mode 70.
* **Saturation.** With two jobs allowed and no 60 Hz pacing, the next
  resolve repeatedly arrived before HTP publication. The
  [overload test](evidence/turnip/stress-1.7.0-npuqueue.txt) produced
  256 midpoints but **0/256** corrections. The sampled pictures matched
  Light. Never infer SR coverage from the number of generated frames.

## Reproduction

Use the [workspace build](../suite/README.md#review-files-and-build) and the
[device precautions](PAIR.md). The isolated program compiles the same
effects chain, loader and Neuron bridge, redirects the configuration and
service descriptors, and supplies its own offscreen queue and input fences.
It does not install the compositor or contact the installed listeners.
The runner copies a pinned driver from the device for each test. The
review archive contains the replay source. The workspace supplies the
toolchain, matching hooks, runtime dependencies and private footage.

`build_turnip.ps1` supports Linux and Windows x86-64 with the matching
NDK and a configured native build. Set `ANDROID_HOME` or supply `-Sdk`.
The workspace runner `run_isolated.ps1` offers only `1.2.0-thor`, `1.6.0`
and `1.7.0`, not the driver in use. The workspace's `THOR_NPU.md`,
"A full GPU", records a GPU-hang register value in every DD-Turnip since 0.6.0
as released. Before a replay that fills the GPU, read that section and
[Timing on the Thor](../temporal_bench/README.md#timing-on-the-thor).

The runner checks the recorder and kernel log before each case. Add
`-IdleOnly` to require launcher focus too. The runner always requires a fresh
NPU heartbeat. For the two fixed sizes, `run-*/context.json` records the SR
context hash. The default graph comes from the workspace.
To compare a different compilation, put its `zerosr15_opt3.ctx` (720p)
or `zerosr20_opt3.ctx` (540p) under `$t/npu_sr/ctx` and pass the reviewed
SHA-256 as `-CandidateContext`. The runner checks it before device contact
and verifies the transferred file. The installed model stays in place.

```powershell
& $python "$j/suite/video_input.py" $video $source --start 140 --frames 128
& "$j/suite/run_isolated.ps1" -OutputRoot $t -Fixture $source -Frames 128 -Runs 96 `
    -Cases 'npu,npu60,npu60j,npu60jm69,lite60j,off60j,lite,off' -Turnip '1.7.0'
& $python "$j/suite/turnip_metrics.py" $run --reference "$source/reference.rgba"
& ./tools/thor-npu/keep-locked.ps1 -Now
```

Set `$run` to the printed local records directory. A bare profile name
selects serial execution. Suffix `60` requests paced two-job submission,
`j` adds phase records, `m69` selects mode 69, and `queue` runs two jobs
without pacing. Use 32 inputs and 256 pairs for the loop tests. The
final queued job drains without another input. Warm-up skips are counted
separately from measured coverage. Quantiles use nearest rank.
`worker_ms` includes any time the host waited before collecting the job.
It is not a DSP execution timer.

### Other input sizes

The Turnip replay has a fixed 1920×1080 target. For a 75% source, use the
same dimensions for extraction and replay. Start with Normal, then add
`-EarlyFold`, `-SameSource` and `-AsyncSource` in that order, one at a time.

```powershell
& $python "$j/suite/video_input.py" $video $source --start 140 --frames 32 --height 810
& "$j/suite/run_isolated.ps1" -OutputRoot $t -Fixture $source -Frames 32 -Runs 96 `
    -Cases npu60 -Turnip '1.7.0' -Height 810 -IdleOnly
```

For odd or non-16:9 inputs also set `--width` and `-Width`. The default
width is floor(height × 16/9). Neither dimension can exceed the target.
A continuous run builds its graph at runtime and records the input size
and worker hash in `context.json`. It cannot take a fixed context override.
`packed_completed` includes warmup replies. Use the measured coverage
and [timing counters](SCHEDULING.md) to assess on-time corrections.

### Recorded fixed-size runs

[Timing rows, driver and output hashes](evidence/turnip/results.json)
cover 23 runs and 2,848 measured pairs. The hardware manifest identifies
the exact tested builds. The package reports any differences in
`turnip-build-match.json`. No game frames are distributed.

[Live DroidDeck measurements](PRESENTATION.md) cover game-layer present
intervals, worker source age and correction coverage during turns on Turnip
1.7.0. Per-picture identity at presentation, recovery after cuts and
input-to-display latency remain open.

## Discarded Grid Lite inputs at 810p

This separate offscreen regression needs no game, footage, Kit or worker.
It checks both a direct input command and an initially unbound input.
Each runs once uninterrupted and again on a fresh Vulkan device. The replay
discards recorded commands at startup and after history fills, retries and
repeats each source, then skips another source. It compares seven textured
1920×1080 outputs per path, including the next frames. This tests recovery
after abandoned commands. It does not simulate a GPU hang.

From this directory, set `overlay` to a current [overlay build](../suite/README.md#review-files-and-build)
with patched `native/dd` sources. For Linux synchronization validation, use
the [host test dependencies](../suite/README.md#performance-and-limits) and select
one ICD. For example, with lavapipe installed at the path below, run

```sh
lvp=/usr/share/vulkan/icd.d/lvp_icd.json
VK_DRIVER_FILES="$lvp" VK_ICD_FILENAMES="$lvp" python3 ../suite/host_chain.py "$overlay/native/dd" --grid-retry
```

For Android, point `ANDROID_NDK_HOME` at the Linux NDK. Use the same
adrenotools build as the private replay. If needed, build its hooks with
`cmake --build "$overlay/native/build" --target main_hook hook_impl`.
Keep assertions enabled.

```sh
bin="$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/linux-x86_64/bin"
cpp="$overlay/native/dd/app/src/main/cpp"
a="$overlay/native/build/adrenotools"
out=$(mktemp -d)
"$bin/aarch64-linux-android33-clang" -std=gnu11 -O2 -fPIE -DZERO_GRID_RETRY=1 \
  -I"$cpp/waylandcomp/src" -I"$cpp/waylandcomp/generated" -I"$cpp/shaders" \
  -I"$cpp/adrenotools/include" -c ../suite/host_chain.c -o "$out/grid_retry.o"
"$bin/aarch64-linux-android33-clang++" -static-libstdc++ -pie "$out/grid_retry.o" \
  "$a/libadrenotools.a" "$a/lib/linkernsbypass/liblinkernsbypass.a" \
  -landroid -llog -ldl -lnativewindow -o "$out/grid_retry"
```

Follow the [device precautions](PAIR.md). Use a new private directory in
`/data/local/tmp` as the shell user. Stage `grid_retry` there as executable
and the verified Turnip library (`libvulkan_freedreno.so`) and matching
`libhook_impl.so` and `libmain_hook.so` in `driver/`. For hooks built with
`c++_shared`, also stage the NDK's arm64 `libc++_shared.so` in `driver/`.
Run
`ZERO_TEMP_TEST=1 MESA_SHADER_CACHE_DISABLE=true ./grid_retry "$PWD/driver/"`
from that directory. Keep the trailing slash. Check for exit 0, the
expected Turnip driver and `changed=0/58060800` on both the `direct` and
`unbound` PASS lines. Retain the log and remove the temporary directory.
