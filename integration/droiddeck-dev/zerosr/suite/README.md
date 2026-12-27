# Building and checking the parts together

This folder has two things: the programs that build, package and check ZeroSR and Neuron+ as a whole, and the older **standalone suite**,
a setup for a rooted device with its own services. The app and the overlay have replaced the suite for playing. Its profiles, checks and
[limits](#performance-and-limits) are described here because the measurements refer to them.

| Programs | For |
|---|---|
| `build_overlay.ps1`, `build_turnip.ps1`, `build_probe.ps1`, `compile_sr.sh` | [Building](#review-files-and-build) the compositor, the driver replay, the probe and the network for the NPU |
| `host_chain.py`, `fit_host_checks.sh` | The compositor's whole chain on a PC, with Vulkan validation |
| `sequence_test.cpp`, `verify_test.cpp`, `verify_bounds_test.cpp`, `protocol_test.cpp` | The rules for labels and history, and the worker protocol |
| `run_isolated.ps1`, `turnip_replay.*`, `pair_probe.cpp`, `metrics.py`, `presentation.*`, `gameplay.py` | Replays and recordings on the Thor, and their analysis |
| `package.py` | The private review archives |

## The standalone suite

For the **DroidDeck Zero** app, see [phone installation and checks](../app/phone/README.md)
(Zero 13 is the latest test pre-release, Zero 12 to 03 stay available), [gameplay comparisons](../app/TESTING.md)
and [build notes](../app/README.md). To keep an existing Steam library on regular DroidDeck
`0.9.0` (`cc7a51d`, or an earlier release for `2943af0`, `0525a46` or `8283f43`), see the reversible [Zero Lab 02 overlay](../app/lab/README.md).
Its private workers run under the app UID. The standalone suite below uses a different service setup.
Zero 05 to 13 have the [jitter-aware accumulator](../TEMPORAL.md). The overlay ZIP of Zero 13 is for DroidDeck `cc7a51d`,
those of Zero 08 to 12 are for `2943af0`, those of Zero 05 to 07 for `0525a46`. Zero 04 has the older TSR stage.

For Skyrim SE on Thor, see the [private gameplay results](../measurements/SKYRIM.md).
At 75% input, try **30 → 120** for NPU SR or **Lite + N+ 30 → 120**
for GPU reconstruction (measured with the older four-phase resolve). The presets below belong to the standalone suite.

Start with **Neuron Light** for GPU-heavy games at 720p to 1080p ×2. Try
**Neuron** for Grid Lite detail with GPU headroom. Both leave motion
estimation and frame generation on Hexagon. **Paired** moves the spatial
CNN to Hexagon too. Its default timing buffers one extra source frame.
The [timing options](../measurements/SCHEDULING.md) can remove that dependency.
With the older four-phase resolve (`tsr=0`), for flicker on wires or small type
compare the optional [Temporal Detail filter](../measurements/DETAIL.md) with Standard.
The default accumulator does not use that setting for the picture.
In [paired worker tests](../measurements/HVX.md), in-place motion votes and a faster
camera search reduced average generation time from 8.64 to 8.36 ms.
Reusing the initial camera estimate and row data in the wide motion search
reduced it from 8.24 to 8.07 ms in a second comparison. These measure
the worker. Output cadence also depends on the compositor and the game.

For games that already hold 60 FPS, see the [Pathogenic comparison](../measurements/PATHOGENIC.md).
In a 29-window Pathogenic 1.5.7 comparison on `8283f43` (with temporary Godot `thread_model=1`),
a one-minute paired run averaged **59.75 game submissions and 119.52 displayed buffers/s** at 75% GPU
busy (versus 90% for Grid Lite + GPU generation), matching 3,625/3,625 corrections and 3,636/3,636
midpoints. In the earlier Pathogenic 1.5.6 runs **paired-60** delivered 119.63–119.87 presentations/s
with 1,914 of 1,920 matching spatial corrections across two movement tests; moving the limiter to
the game layer accounted for most of the gain in coverage. Two game processes exited unexpectedly on
Godot's default rendering thread during the earlier tests, so keep this profile experimental.

For the [standalone 720p ×2 test in Skyrim](../measurements/QUEUE.md), **paired-40** produced
79.94 presentations/s through four turns, kept every measured correction
and never left more than two refreshes between pictures. **paired-adaptive**
uses GPU timing to change the input rate as the view changes. It reached
81–83/s there with occasional three-refresh gaps. **paired-60** reached
114–116/s with reduced game detail and spatial-only SR, at the cost of
missed corrections. All three are opt-in. The profiles leave game graphics
settings unchanged.
See [earlier live tests](../measurements/PRESENTATION.md) and the [three-driver replay](../measurements/TURNIP.md)
for the distinction between game throughput and pipeline cost.

## Profiles

Each profile has a game-layer file and a compositor file. Changing one alone
can jitter a game whose compositor never consumes the offsets. All enabled
profiles request SPIR-V RGSS4 and keep automatic exclusions enabled. Only
explicit ×2 profiles force generation. The stock example returns control to
DroidDeck and disables the trial. It does not uninstall files.

| Profile | Spatial residual | Frame generation | Purpose |
|---|---|---|---|
| neuron | GPU Grid Lite | Neuron+ 70 | Main quality candidate |
| neuron-light | None | Neuron+ 70 | First Turnip pacing test. Jitter reconstruction stays on |
| gpu | GPU Grid Lite | ZeroFG ReallyZero | Explicit route for systems without the NPU services |
| sr-only | HTP ZeroSR | Off | Compare scaling without generated frames |
| paired (lab) | HTP ZeroSR | Neuron+ 70 with per-pair VTCM | Test both services under game load |
| paired-40 (lab) | Same as paired | Same as paired | Cap the game's presentation thread at 40 FPS |
| paired-adaptive (lab) | Same as paired | Same as paired | Regulate game submissions for 120 Hz ×2 using compositor feedback |
| paired-60 (lab) | Same as paired | Same as paired | Keep the queue wait with a fixed 60 FPS target for lighter scenes |
| htp-gpu (lab) | HTP ZeroSR | ZeroFG ReallyZero | Control for NPU and GPU contention |
| stock | DroidDeck | UI choice | Baseline |

### Resolution support

- **GPU Grid** uses the 1.5× head for even inputs at exactly that ratio
  and the 2× head for exact doubling. Lite and Full use their continuous
  heads for other upscales. See [model selection](../compositor/jitter_sr_hook.h).
- **NPU SR** uses ZeroSR15 for 1280×720 → 1920×1080 and ZeroSR20 for
  960×540 → 1920×1080. For [other supported upscales](../npu_sr/zsr_npu_proto.h),
  Hexagon computes features at the source size and the GPU reconstructs
  the requested output. The protocol requires at least 64 pixels on each
  input axis and at most 4096 on each output axis. For example, 75% of a
  2048×1152 panel uses a 1536×864 input. See
  [continuous Grid Lite timings](../measurements/HTP.md#continuous-grid-lite-on-thor).
- **Neuron+** accepts linear RGBA8 at 1280×720 or 1920×1080. It requires
  queue support and importable hardware buffers. Zero 04 and newer can also
  [fit a copy for generation](../app/README.md#render-size-and-neuron-fitting).
  This optional step leaves the SR input and output dimensions unchanged.

A missing HTP correction leaves the base reconstruction. A missed Neuron+
generation leaves the real frame. Neither triggers a switch to the GPU
equivalent. Start with ×2 and mode 70. Treat ×3, ×4, mode 69 and Grid Full
as experiments when comparing tail latency.

## Rendering path

```text
real game draw
  └─ optional vertex offset ── phase record keyed by process and frame
                ↓                            ↓
             real color ────── motion search
                │                            │
         spatial residual              motion and phase check
         HTP / GPU / none                    │
                └───────── current scene + accumulated history
                                             ↓
                                  reconstructed real A, B
                                             ↓
                              Neuron+ or ZeroFG → midpoint
                                             ↓
                                   paced A, midpoint, B
```

**Injection.** The game-side layer modifies eligible vertex position writes
and reads the phase through a Vulkan buffer device address. The four offsets,
in sixteenths of an input pixel, are (−2, −6), (6, −2), (−6, 2), (2, 6).
A static edge crosses a slightly different set of pixel centers on every
frame. Reversing those offsets lets the compositor recover coverage that a
single frame missed. The depth checks, pass filters and clip-space W guard
reduce HUD and fullscreen movement. They cannot identify every game element.
Viewport offsets produced black tiles with negative-height viewports in earlier
Turnip tests. Keep that method out of the default profiles.

**Admission.** The game publishes a ring through `JITTER_TRIAL_SHM`. The
compositor checks the version and sequence, source size, freshness, applied
draws, game PID, cadence, pattern and actual offsets. The four-phase resolve
needs eight consecutive observations, two complete cycles. The accumulator
needs eight, which may have gaps, and only one once the picture check has
passed on frames of 50 draws or more. A repeated record on the same image does
not advance history. Missing, ambiguous or invalid records refresh live color
and break the lock. A process, orientation, size or pattern change starts
another run. The timestamp and frame index remain a heuristic across Wayland.
The record is written before present returns. Multiple swapchains, failed
presents and rapid cuts need an explicit source token or a conservative reset.

**Reconstruction.** By default (`tsr=1`) one recursive accumulator at output
size registers each frame against its history and adds its samples where the
jitter put them ([jsr_acc.h](../compositor/jsr_acc.h)). A pixel that motion does
not explain falls back to the spatial picture, unless it repeats with the
jitter, as things thinner than a pixel do. There is no whole-screen motion
gate. With NPU Grid the picture can be older than its label, so the accumulator
finds that lag from the pictures. `tsr=0` selects the older four-phase resolve,
which estimates motion from same-phase differences and gates on camera motion.
See [how it works](../TEMPORAL.md) and [the bench and limits](../temporal_bench/README.md).
The TAA probe can request that the injector stand down. Generated frames
never supply fresh history. Both GPU Grid and HTP use the same R8 residual
contract and final Vulkan resolve. `grid=off` keeps that resolve.

**Generation.** The compositor feeds reconstructed images to one explicit
backend. The new bridge separates backend choice from the UI multiplier
and keeps a failed GPU start from blocking a Neuron start, or vice versa.
The paired profile requests the new owner protocol automatically. A worker
mutex serializes HTP calls and FG calls inside this compositor process.
Other processes do not share that mutex. The legacy deployment helper still
protects the old binaries from an incompatible pairing.

## Performance and limits

[Paired measurements](../measurements/PAIR.md) include the pre-symmetric hardware results, methodology
and raw timing files (512-pair F1 at **15.68 ms median and 16.40 ms p95**, prebuffered with one
extra real frame of lookahead). Switching the six 3×3 convolutions to bit-identical one-cell
`MIRROR_SYMMETRIC` padding ([HTP build and timings](../measurements/HTP.md)) cut 720p HTP `graphExecute` from
**5.48 to 1.32 ms** under concurrent Neuron+ replay (isolated `4,875 → 781 µs`) and paired worker
median from **16.00 to 11.65 ms** (`92 → 0` over 16.67 ms). Opt-in split submission (`early_fold=1`,
[paired NPU scheduling](../measurements/SCHEDULING.md)) further lowered estimated ready median from `13.38` to
`12.80 ms` (spatial) and `14.25` to `13.19 ms` (jitter fixture, `5 → 0` over 16.67 ms). On the GPU
FG route, [ReallyZero direct RGBA8 output](../app/gpu/DIRECT.md) saves `118–138 µs` per generated
frame across three Turnip builds. None of these offscreen timings alone establishes 120 Hz scanout
or input latency.

ZeroSR now leaves [FastRPC polling](../measurements/POLLING.md) to the driver. In the paired 720p test,
the service used 0.47 ms of CPU time per call, down from 1.43 ms. The graph took 0.12 ms
longer on average. Both versions applied all 184 corrections in this test.

The [Turnip replay](../measurements/TURNIP.md) adds the GPU upload, real compositor
shaders, Neuron input fences and readback of both pictures. Paired uses
the queued input fence and renders the preceding source with its own
residual and phase. A late result leaves that frame without neural detail.
Standalone HTP and HTP + GPU ZeroFG now use the same source selection.
Each direct presenter hands the worker its recorded input after its own
submission fence passes. A failed submission produces no request. None
of the three HTP paths drains the entire queue per input. The tradeoff
is one input interval of latency, about 16.67 ms at 60 FPS. The ninth
720p history image costs about 3.52 MiB before alignment. For the lowest
latency choose GPU Grid or skip the neural correction.

The compositor sizes its history by the selected reconstruction method.
Turning the jitter pattern off sets `temporal=0`. This also ignores any
phase record left by the previous game. Older config files default to
`temporal=1`. The figures below count RGBA8 history alone at 1280×720.

| Phase history | Base or GPU Grid | HTP |
|---|---:|---:|
| Off | 1 image · 3.52 MiB | 2 images · 7.03 MiB |
| On | 8 images · 28.13 MiB | 9 images · 31.64 MiB |

The table counts the input history only. The accumulator keeps its own
images on top.

Changing this setting waits for the previous GPU work once and starts
a new history. Sharpness and correction strength preserve it.

GPU Grid now skips its convolution on a repeated, unchanged history entry.
With `tsr=0` the motion and camera passes can reuse their previous results too. Paths
without GPU Grid avoid four full-input RGBA16F feature images, **28.125 MiB
at 720p** before alignment. This is an allocation calculation. Measure
GPU time and resident bytes on Turnip before assigning a speedup.

The compositor creates the luma fold only for HTP. GPU Grid builds its
convolution passes and the requested scale's output shader on first use.
If device creation succeeded without extended storage image formats, Grid
stays off and the base resolve remains available. The same applies when
the required R8 or RGBA16F format features are absent. The base path binds
a single unused texel in place of a full output-sized residual.

On Linux, point `python3 host_chain.py` at the patched DroidDeck source
directory produced by `build_overlay.ps1` (`native/dd`). It needs Vulkan
headers, a Vulkan loader, the Khronos validation layer and a driver such
as lavapipe. Without the layer it draws everything and then stops with
"validation failed or incomplete". Any copy of the layer will do, such as
the one in Steam's runtime (`steamrt64/libVkLayer_khronos_validation.so`):
write a manifest for it and name its folder in `VK_LAYER_PATH`.
`--continuous` also compares the pixels with NumPy. Pass `-I` for a separate header directory. The test creates
devices with and without extended formats, renders through the real
effects chain and changes resolution and backend in one session. It
uses controlled corrections and a simulated source clock to verify
pixels on matches, stale results and missed frames. It drops recorded
Grid and NPU inputs and checks retries, skipped sources and receipts.
Cases include a missing presenter handle, a negotiating worker and
a submitted NPU fold with a discarded resolve. If FG declines but the
real image is submitted, repeats must preserve its source and correction.
Paired receipts must still match the request when sent, even if jitter
was inactive. SR counters track recordings, including discarded commands.
They do not measure successful submissions or displayed frames.
For continuous HTP, the test checks every folded luma byte and
publishes synthetic packed features. The Vulkan decoder must match
an independent evaluation of the 216 original coefficients at 289
locations per geometry, including all four corners. The six geometries
include portrait, near-unity, one-axis and 75% inputs. This test runs
without a DSP and does not measure frame time.

For spatial Grid Lite and Full, `--continuous` also checks nine fixed
locations in three geometries against the independent NumPy prediction.
The peak limits are five byte levels for an output and three for its
difference from the uncorrected image. Four locations on each 75% input
are outside the seeded sample. At the other location, (35, 290) in the
486 × 353 image, rounding the central bilinear lookup between axes
changed the predicted Lite adjustment from −15 to −19 on Lavapipe.

The spatial shader keeps the same cubic base and clamp. When the maximum
slope of the gated correction exceeds one, it recomputes the central sample
for that gate from four neighbours with three RGB gathers. This is confined
to continuous Grid. The fixed-ratio heads, temporal shaders and the
continuous knot decoder use their previous calculations.

Earlier measurements from the original jitter trial explain the choice of
profiles. At 720p the light resolve took 1.02–1.42 ms, Grid Lite 4.11–4.49
and full Grid 7.45–7.83. Those are isolated GPU figures on earlier binaries,
and the two Grid figures include the network. Today all of ZeroSR takes 1.2 ms
of GPU time a frame at 615 MHz, 720p to 1080p, network not counted since it
runs on the NPU. The spatial picture alone takes 0.34 ms
([breakdown](../TEMPORAL.md#what-it-costs)).
Earlier Gloomwood captures gave 0.031 pixel phase error over 41,754 edges.
Gloomwood locked 300/300 frames and Ace Combat 7 locked 296/300. Noita
exercised 2D exclusion and Deadzone exercised native upscaling exclusion.
The stationary synthetic wire test rose from 14.34 dB with unjittered
Lines 4 to 19.83 dB with phase-aware reconstruction. Recheck all of these
on the new stricter reader.

**Separate implementations.** The Grid/HTP residual and phase-aware resolve
here differ from the independent ZeroSR Lines 4 release candidate. Preserve
Lines 4 as the comparison for unjittered video and games. The HVX-only SR
experiment still needs a usable image handoff. Its kernel timing alone
cannot be substituted for this compositor. The upstream ZeroFG pin provides
ReallyZero. Neuron+ uses the separate resident owner and inline library.

## Review files and build

Build both private archives from a clean Thor workspace with its Git
history. The Android export alone lacks the workspace base revision.
Both ZIPs include a SHA-256 inventory, guides and measured results from
the committed evidence tree. Commit a new report before packaging it.

- **Zero-review.zip** includes source, readable shaders, patches,
  build helpers, profiles and analysis tools. The `source/` subtree
  follows the layout of `tools/thor-npu/zerosr/`.
- **Zero-private-arm64.zip** includes the inline library, compositor,
  game layers, owners, DSP skeletons, launchers and probe. Open source
  and script references in the review ZIP or the full workspace.

Neither ZIP contains an APK, installer, game data, SDK, QNN runtime,
HTP contexts or a startup service. Check each dependency and model
before public redistribution.

| Patch in the review ZIP | Apply from | Base |
|---|---|---|
| `droiddeck.patch` | DroidDeck checkout root | `c83d4bcec255bae98a2754b84294507ee485f8cd` |
| `neuron-resident.patch` | `tools/thor-npu/zerofg/bench/resident/` in the Thor workspace | `6bd843f8` |
| `neuron-motion.patch` | Thor workspace root | `6bd843f8` |

The last two patches belong together. The 720p publisher includes
`neuron_pair.h` from outside the resident directory. Apply both to the
workspace revision above. Keep the upstream Neuron+ tree separate.

ZeroFG keeps the RC7 API from `1e4b887c` and takes the DenseFlow, HUD and
Vulkan updates from [PR 8 at 61f264b](https://github.com/ZeroFGLabs/ZeroFG/commit/61f264b2e524675a5eeadbf21bab0f126060b6a3).
The [GPU exporter](../app/gpu/README.md#engine-and-abi) needs both trees
in a local checkout or bare mirror. It never fetches. The review archive
keeps the exporter, patch and pin together in `app/gpu/`.
Place the matched `neuron_fg/libzfn.a` in `app/src/main/cpp/waylandcomp/src`.
The full workspace is required to rebuild the DSP artifacts. Build the
owner, skeleton and client together. Never mix a new client with an old
session owner in the paired profile.

To reproduce in the Thor workspace, follow [the probe build](../measurements/PAIR.md)
using a fresh output root in staging. Set `$dd` and `$fg` to local repositories
containing the pinned commits. Set `$stock` to the extracted app library directory.

`build_overlay.ps1` has a Linux path and takes `-BaseRevision c83d4bc`
(default), `8283f43`, `0525a46`, `2943af0` or `cc7a51d`. For the last two it also links
with the `libwayland-server.so` beside the reference, from the same APK. `build.ps1` and `build_turnip.ps1` below
still call Windows NDK tools, so they do not run on Linux as written.

```powershell
& "$j/layer/build.ps1" -WorkRoot "$t/layer" -TestSpv
& "$j/suite/build_overlay.ps1" -DroidDeck $dd -ZeroFG $fg -OutputRoot $t `
    -Reference "$stock/libdroiddeckwayland.so" -Runtime "$stock/libc++_shared.so"
& "$j/suite/build_turnip.ps1" -OutputRoot $t
& $python "$j/suite/package.py" $t "$t/bundles"
```

The build exports clean native trees, checks the patch, compiles
`droiddeckwayland` for Android API 26 and checks its C and JNI interface,
library dependencies and C++ imports against the app. In this build all
725 non-C++ exports and eight required libraries matched the stock copy.
Nine weak C++ definitions present in stock were absent and five C++ symbols
were added. All dynamic export names matched the earlier jitter build
(`35e2b7269b3c`). This is a link check. XR targets are
excluded. The separate lab executables target Android 33. Choose the
Bionic or glibc layer according to the **game process**. The host must
supply `JITTER_TRIAL_CONFIG`, `JITTER_TRIAL_SHM` and the shared auto-skip
location. The included files are examples. Do not replace a user's config
or start another cDSP loader.

## Suggested review order

1. Review the owner lifetime change and IPC tests independently. Validate
   old-client compatibility, refusal, timeout and session drain.
2. Review the phase reader, GPU resource lifetime and routing against the
   pinned compositor. Test a role change without changing the multiplier,
   a repeated source, a dropped phase, menus, a restart and a resize.
3. Run neuron-light and neuron at 60 real Hz under Turnip, then run paired
   on the exact same sequence. Record 8.33 ms present intervals, real
   input age, actual midpoint count, late pairs, GPU waits and thermals.
   Compare a high-motion F1 segment, a hard cut, moving HUD text, thin
   geometry and native TAA. Keep per-driver results separate.
4. Expose paired in a product UI only after a capability handshake, a
   compositor-to-source identity check and a validated service lifecycle.
   A private replay does not establish those properties.
