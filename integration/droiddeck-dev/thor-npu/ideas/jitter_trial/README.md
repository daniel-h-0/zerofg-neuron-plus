# DroidDeck jitter injection and reconstruction

For arbitrary input and panel sizes, see [continuous Grid](https://github.com/daniel-h-0/ZeroSR/blob/main/direct15/CONTINUOUS.md).

The development compositor projects the Lite and Full weights once when the input
or output geometry changes. The continuous shader reads 18 vectors per head
instead of 54. Both the GPU and packed NPU feature paths use the same projection.
The NDK 28 shader shrank from 11,444 to 7,824 bytes. Six software Vulkan comparisons
including 1536×864 → 2048×1152 matched the prior output exactly across 4,710,462
pixels per head. This checks the math on the host. Device timing remains open.
Use `suite/host_chain.py PATCHED_DROIDDECK --continuous --direct-r8 --zerosr ZEROSR_CHECKOUT`
to check the model bytes, both projected blocks and the rendered output.

Start with the [combined FG/SR integration guide](suite/README.md) for current profiles,
packaging, and benchmarks:
- **Dual-NPU & HTP speedup:** [per-pair VTCM leasing](suite/PAIR.md),
  [4.1× symmetric HTP ZeroSR](suite/HTP.md), [early NPU scheduling](suite/SCHEDULING.md), and
  [Turnip replay](suite/TURNIP.md).
- **Live Thor 120 Hz gameplay:** [Skyrim presentation & queue pacing](suite/PRESENTATION.md)
  ([queue study](suite/QUEUE.md)) and [Pathogenic 29-window comparison](suite/PATHOGENIC.md).
- **Android packaging (no root & Lab overlays):** side-by-side [DroidDeck Zero 03](suite/droiddeck/phone/README.md)
  ([Zero 01 guide](suite/droiddeck/TESTING.md), [build notes](suite/droiddeck/README.md)),
  reversible [Zero Lab 02 overlay](suite/droiddeck/lab/README.md) for regular DroidDeck `0.8.0085`
  (`c83d4bc` and `8283f43`), and [offscreen GPU probe / ReallyZero direct RGBA8](suite/droiddeck/gpu/README.md)
  ([direct timings](suite/droiddeck/gpu/DIRECT.md)).
- **Component test suites:** [Vulkan layer checks](layer_tests/README.md),
  [native worker/queue checks](native_tests/README.md), and [resolve/shader checks](resolve_tests/README.md)
  ([spatial Grid scene input](resolve_tests/SCENE.md), [HUD turn guard](resolve_tests/turns.md)).

The deployment commands at the bottom of this file manage only the earlier standalone rooted-daemon
Thor installation (`35e2b7269b3c`).

`VK_LAYER_THOR_jitter_trial` + our fused `libdroiddeckwayland.so` compositor pass inject
deterministic sub-pixel projection jitter under unmodified Vulkan/DXVK/vkd3d 3D games and fuse
4-phase Period-4 rest-state super-resolution with Astra ZeroSR's `Grid15`/`Grid15Lite` (1.5×) and
`Grid20`/`Grid20Lite` (2×) neural spatial core (on GPU or Hexagon HTP) plus ZeroFG ReallyZero /
`Neuron+` HVX frame generation — keeping sub-pixel geometry (wires, rigging, fences, thin text,
alpha-cutouts) resolved at rest while automatically skipping in-game upscalers (FSR4/XeSS/DLSS),
internally scaled render passes, 2D games, and native TAA.

Built for Android Bionic `aarch64` (`NEEDED libc.so`, active in DroidDeck's Bionic runtime),
Linux glibc `aarch64`, and Windows x64, and packaged both as standalone no-root **DroidDeck Zero**
APKs (`com.droiddeck.launcher.zero`) and as reversible **Zero Lab** overlays over regular DroidDeck
`0.8.0085` (`c83d4bc` / `8283f43`). The earlier global Thor trial preserves exact stock rollback
material in `recovery\thor_jitter_trial\20261216-pre-jitter\`.

## Hardware & architectural verdict (thorless investigation)

Upstream Mesa Turnip (`src/freedreno/vulkan/`, audited against `main`) plus multi-GPU testing
(RTX 5080, AMD Radeon iGPU, Mesa Lavapipe) and real ZeroSR Lines 4 (`live.exe`) benchmarks
narrowed the design space cleanly:

| Mechanism | Turnip / Adreno 740 support | Empirical result | Verdict |
|---|---|---|---|
| **VRS** (`VK_KHR_fragment_shading_rate`) | Pipeline rate supported | Coarsens fragment shading; never moves raster coverage or sub-pixel centers | **Ruled out** |
| **`VK_EXT_sample_locations` (1×)** | **Unsupported** (`tu_device.cc:1019`: only `2_BIT \| 4_BIT`, `1_BIT` removed for Adreno silicon) | On desktop NVIDIA/AMD, resolves wires (`19.55 dB`) but fails to shift center-interpolated UVs (`19.44` vs `26.72 dB` paint) and corrupts same-pass HUDs | **Ruled out** |
| **`mode=viewport`** (`VkViewport.x/y` shift) | **Native** (`viewportSubPixelBits = 8`, `tu6_emit_viewport` float offsets, exact flip-Y scissor clamp, zero LRZ hit) | Bit-for-bit identical to `mode=spirv` across all 3D regions (`max_diff = 0/255` on RTX 5080 & AMD); shifts orthographic 3D; shifts same-pass Z-sorted HUDs | **Fallback / ortho mode** |
| **`mode=spirv`** (BDA vertex `Position` patch + `w != 1.0` guard) | **Native** (`bufferDeviceAddress = true`, no `shaderInt64` required via `uvec2` bitcast) | Bit-for-bit identical to `mode=viewport` on 3D (`max_diff = 0/255`), zero descriptor/push-constant collisions, **0 changed pixels** on separate-pass HUD, same-pass `depthTest=OFF` HUD, AND same-pass Z-sorted `w == 1.0` HUD | **Primary backend** |

### Why ZeroSR must consume injected jitter natively

Feeding layer-jittered 540p/720p frames blindly into unmodified ZeroSR Lines 4 fails:
`Line4HistoryCamera` locks onto the unjittered grid (`cam_err ≈ 0.64 px`, `confZ = 0.00`), leaving
wires worse than `off` with severe 60 Hz display wobble (`RMS 16–22 / 255`). Even supplying exact
jitter deltas via the official 720p `lines4-bridge` (`motion.bin`) is insufficient because
`HistoryBridge`/`HistoryRefine` re-run local regularized LK over the 1-spp aliased input and
pull `(+0.75, -0.25)` down to `(+0.365, -0.106)` (`wobble RMS = 11.82`).

When ZeroSR consumes the exact jitter offset directly (via a 2-bit DroidDeck phase tag + a
3-state per-pixel Period-K classifier), rest-state reconstruction dramatically exceeds both
unmodified Lines 4 and native 1080p 1-spp while keeping HUDs, 2D menus, repeated Gamescope
frames, and animated foreground objects artifact-free.

## Layout

| File | Purpose |
|---|---|
| `jitter_trial_layer.c` | `VK_LAYER_THOR_jitter_trial` (`off`, `viewport`, `spirv`, `sampleloc`, GPL, static-VP promotion, DXVK flip-Y & secondary CBs) |
| `spirv_jitter.h` | Standalone C11 SPIR-V binary rewriter (`PhysicalStorageBuffer64` BDA load, `floatBitsToUint(pos.w) == 0x3f800000u` guard, branchless `OpSelect`) |
| `stub_libc.c` | Minimal `GLIBC_2.17` link stub for cross-building `aarch64` `.so` without a glibc sysroot (never shipped) |
| `test_spirv_patch.c` | CLI test harness validating 6 shader archetypes against NDK `spirv-val --target-env vulkan1.2` |
| `build.ps1` | Cross-builds aarch64 `.so` (with `llvm-readelf` ABI/BTI+PAC/TLS checks), Windows x64 `.dll`, harness, manifests, and `-TestSpv` |
| `harness/` | Zero-cooperation 5-pass 3D Vulkan stress renderer (`jitter_harness.c` + 7 GLSL shaders: shadow map, depth prepass, `EQUAL` G-buffer, deferred lighting, 3 HUD types, `--flip-y`, `--secondary`, `--static-vp`, `--ssaa`) |
| `run_matrix.py` | Multi-GPU (RTX 5080 + AMD Radeon) & 11-topology verification runner |
| `run_zerosr_bench.py` | Real ZeroSR Lines 4 (`live.exe`) 540p/720p + `pan_stop` benchmark runner |
| `compositor/` | Fused DroidDeck Wayland compositor hook (`jitter_sr_hook.h`, `jitter_npu_grid.h`, `jitter_sequence.h`, `jitter_verify.h` (probe and lock gate, host-tested by `suite/verify_test.cpp`), `zsr_unfold.h`, `zero_fold.h`, `zero_transport.h`), async ZeroFG `Neuron+` HVX backend (`framegen_neuron.h/.cpp`), shared-memory/constant-tap compute Grid heads (`grid_head15.comp`, `grid_head20.comp`), `luma_fold.comp`, rolling 8-frame periodicity + `g_cam` gate (`jitter_motion.frag`, `jitter_rolling.frag`, `jitter_cam.frag`), and Standard / Spatial / Temporal Detail / Direct-R8 `jitter_sr.frag` variants |
| `npu_sr/` | Hexagon QNN HTP `ZeroSR15`/`ZeroSR20` worker (`zsr_npud.cpp`), `rpcmem` `SCM_RIGHTS` protocol (`zsr_npu_proto.h`, linear and cells-only layouts), build (`build_npu_sr.ps1`), and legacy daemon helper (`thor_zsr_npud.ps1`) for `grid=npu` |
| `neuron_fg/` | Hexagon HVX `ZeroFG Neuron+` worker (`neuron_npud.cpp`, session-resident and per-pair `ZFN_CACHE_PAIR` VTCM lease), 128 KiB FastRPC RPC stack initializer (`owner_stack_init.cpp`), benchmarker (`neuron_fg_bench.cpp`), build (`build_neuron_fg.ps1` from `zerofg/bench/resident/`), and legacy daemon helper (`thor_neuron_npud.ps1`) for `fg=neuron` |
| `npu_hvx/` | Pure-integer 4-thread Hexagon v73 HVX Jitter-SR prototype (`hvx_jitter_core.h`) + `40×23` `ZSM1` jitter-aware `Neuron+` motion bridge (`jitter_neuron_bridge.h`), FastRPC skeleton (`worker.cpp`, `jitter_hvx.idl`), bench/bit-exact verifier (`jitter_hvx_bench.cpp`), and WSL+NDK build (`build_hvx.ps1`) |
| `suite/` | Combined ZeroSR + ZeroFG + Neuron+ integration suite: dual-NPU per-pair VTCM probe (`PAIR.md`), `MIRROR_SYMMETRIC` HTP compiler & verifier (`compile_sr.sh`, `verify_sr.py`, `HTP.md`), `early_fold` scheduler evidence (`SCHEDULING.md`), Turnip 3-driver replay (`TURNIP.md`), live Skyrim/Pathogenic presentation & 29-window gameplay analyzers (`presentation.py`, `gameplay.py`, `PRESENTATION.md`, `QUEUE.md`, `PATHOGENIC.md`), and review archive packager (`package.py`) |
| `suite/droiddeck/` | Android packaging & UI: app-private child launcher (`zero_child.h`), Compose Zero Lab panel & 15s gameplay sampler (`Zero*.kt`), side-by-side no-root **DroidDeck Zero 01/02** builders (`build.sh`, `phone/` with experimental SM8850/v81), reversible **Zero Lab 01/02** overlays (`lab/` for `c83d4bc` & `8283f43`), and `libzerogpucheck.so` offscreen Vulkan/ReallyZero direct RGBA8 probe (`gpu/`) |
| `layer_tests/` | Multi-GPU, Lavapipe sync-validation, Turnip replay, Vulkan 1.3 dynamic rendering, static-viewport, cadence, and CPU/memory cost tests for `VK_LAYER_THOR_jitter_trial` |
| `native_tests/` | Host socket protocol, SR service, Grid worker ownership, direct-R8 cell, Lavapipe Neuron+ queue, `early_fold`, private child launch, and ARM64 NEON unfold verification suites |
| `resolve_tests/` | Shader SPIR-V parity (`check.py`), 304-case resolve/rolling/Temporal Detail/HUD-stroke/camera-turn/scene-input/Grid20 pixel & Turnip timestamp suites |
| `thor_jitter_deploy.ps1` | Legacy rooted-daemon install/enable/status/disable/rollback helper for the earlier `35e2b7269b3c` DroidDeck global setup (`-GridMode`, `-FgMode`, `-FgMult`, `-NeuronMode`, `-NpuSync`, `-NoTaaSkip`) |

## Build and PC verification

```powershell
# Build aarch64 .so + Windows x64 .dll + harness + run 6-archetype spirv-val suite
.\tools\thor-npu\ideas\jitter_trial\build.ps1 -TestSpv

# Multi-GPU & 11-topology matrix (writes to staging\jitter_trial\matrix\)
. .\scripts\workspace_runtime.ps1; $py = Resolve-WorkspacePython
& $py -X utf8 .\tools\thor-npu\ideas\jitter_trial\run_matrix.py

# ZeroSR Lines 4 + lines4-bridge + 4-phase HUD mask benchmarks (writes to staging\jitter_trial\zerosr_bench\)
& $py -X utf8 .\tools\thor-npu\ideas\jitter_trial\run_zerosr_bench.py
& $py -X utf8 .\tools\thor-npu\ideas\jitter_trial\run_phase4_final.py
```

Build outputs land in `staging\jitter_trial\build_out\out\` (`jitter-trial-linux-aarch64\` and
`jitter-trial-windows-x64\`) plus `SHA256SUMS.txt`. The `aarch64` `.so` is checked with
`llvm-readelf`: `AArch64 DYN`, `NEEDED libc.so.6` (`GLIBC_2.17`, 16 imports, zero `libm`), 3
layer exports, BTI+PAC note, no Android note, no TLS.

## Settings

Environment variables set defaults; `JITTER_TRIAL_CONFIG` (reread every 0.5 s at frame boundary)
overrides them live:

- `mode=off|viewport|spirv|sampleloc` (`JITTER_TRIAL_MODE`, default `viewport` in standalone layer; all `suite/` and Android profiles use `spirv` for Adreno 740 flip-Y safety)
- `pattern=off|rgss4|grid2x2|diag2|halton8|fixed` (`JITTER_TRIAL_PATTERN`, default `rgss4`; all
  offsets are exact `1/16 px` integers strictly inside `[-7, +7]` so `|j| <= 0.4375 < 0.5`; Android UI exposes only `off`, `rgss4`, and `grid2x2`)
- `fixed_x=<int>` / `fixed_y=<int>` (in `1/16 px` units when `pattern=fixed`)
- `skip=swapchain,ldr,depthonly,fullscreen,small` (`JITTER_TRIAL_SKIP`, default `swapchain,ldr,fullscreen,small`)
- `require_depth=0|1` (`JITTER_TRIAL_REQ_DEPTH`, default `1`: render pass must carry a depth attachment)
- `require_depth_state=0|1` (`JITTER_TRIAL_REQ_DSTATE`, default `1`: pipeline must have `depthTest || depthWrite`)
- `w_guard=0|1` (`JITTER_TRIAL_W_GUARD`, default `1`: `mode=spirv` skips vertices with bit-exact `w == 1.0`)
- `match_res=auto|any|WxH` (`JITTER_TRIAL_RES`, default `auto`)
- `flip_y=auto|0|1` (`JITTER_TRIAL_FLIP_Y`, default `auto`, latched once per frame boundary)
- `step_on=present|submit` (`JITTER_TRIAL_STEP_ON`, default `present`; use `submit` for headless offscreen tests)
- `pace_fps=<30..120>` (optional game-side present rate cap; e.g. `40` for `paired-40`, `60` for `paired-60`)
- `queue_us=<µs>` (optional bounded wait for compositor submission receipt after present; e.g. `25000` for `paired-adaptive` / `paired-60`)
- `queue_next=2` (optional, non-paired SPIR-V test profiles only, with a positive `pace_fps` and `queue_us`; Linux/Android):
  the previous present's receipt is awaited and the cap applied on entry to the next present instead of after the current one.
  With exactly `pace_fps=60` and `queue_us=25000`, each entry into this mode first spaces four publications 25 ms apart
  (40 fps) to drain a compositor backlog, then resumes 60 fps. A changed `queue_next`, `pace_fps`, `queue_us`, `mode`, `pattern` or `step_on` counts as a new entry; rereading
  an unchanged file does not. Once 5 s have passed since the last drain, a new swapchain, or a gap of at least 33.3 ms
  after 120 stable periods, re-arms it. Only the literal value `2` is recognised; any other value, or no key, keeps the
  post-present receipt and cap. The layer cannot detect a paired route, so leave this key out of paired configs.
- `log_every=<sec>` (`JITTER_TRIAL_LOG_EVERY`, default `5`), `dump=<token>` (dumps one frame's passes/draws),
  `JITTER_TRIAL_LOG` (log file, else stderr), `JITTER_TRIAL_PHASE_LOG` (optional per-frame phase ledger).

The compositor reads `compositor.conf` (all keys in the header of `compositor/jitter_sr_hook.h`). Three of
them decide whether and how the temporal resolve may trust the labels:

- `auto_skip_taa=0|1` (default `1`): when the probe finds the game's own TAA damping the jitter (gain
  below `0.35`, fifteen windows at 50 or more draws), write `auto-skip.state` so the layer stops
  jittering that process. With `0` (DroidDeck writes it for any pattern but `rgss4`, or when the user
  turns TAA detection off) a LOW vote counts for nothing: no file and no hold.
- `verify_jitter=0|1|2` (default `1`): the lock gate in `compositor/jitter_verify.h`. The layer credits a
  draw when it patched it, not when it moved pixels, and one draw per draw call whatever its instance
  count, so labels alone can name jitter that is not in the picture. `0` locks on admitted labels alone
  (the behaviour before this key). `1` locks provisionally while each of the last 8 frames had at least
  50 jittered draws, as perspective play does, until the probe refutes it (DEAD: at rest, fewer than
  10 % of the textured pixels move with the labels and their median gain is below `0.10`, in four
  windows the former probe left without a vote; or AUTO-SKIP); a PASS confirms it. Below 50 draws
  nothing locks until the probe passes windows at that level. After any PASS the lock needs, in each
  of the last 8 frames, at least half the fewest draws seen in the passing windows (between 2 and
  50), so a batched renderer locks, a game verified at 60 draws still locks at 40, and a one-draw
  menu does not. `2` locks only after a PASS. With `1` or `2` the probe runs even when
  `auto_skip_taa=0`. Windows below 50 draws (by their fewest) have their own verdict, PASS or DEAD,
  never AUTO-SKIP, so a menu cannot write the skip file for play nor end play's probe. Verdicts hold
  for the game process and the layer's mode, pattern and flags. After DEAD the probe copies one
  5-frame window per 245 eligible frames, or at once when the draws more than double. Each reason
  for resolving spatially is logged once, for example `no jitter in this game's picture: temporal
  resolve off` (at 50 draws or more) or `no jitter in the picture on this screen (menu or 2D game)`.
- **Automatic RGSS4 phase alignment** runs with verification enabled, at least 50 credited
  draws per frame and the default `phase_lag=0`. The layer publishes before calling present.
  A coherent ledger head can run ahead of the image arriving through the compositor.
  Using the same three measured shifts, the probe compares all rotations with both vertical
  signs. The winning positive gain must fall within 0.55–1.45, leave at most 15% unexplained
  and beat the next fit by 25 percentage points. Four distinct starting phases must agree.
  `TAA probe PHASE` records the rotation added modulo four. This determines sample positions
  only. Producer indices, receipts, frame pacing and the layer stay unchanged.
  The hook discards old history and requires a fresh high-draw PASS before accumulating.
  After PASS it periodically checks another window and checks again after a sequence break.
  Changing game identity or rebuilding the history clears calibration. Explicit nonzero
  `phase_lag` keeps manual control. GRID2X2 retains its direction test because a two-position
  rotation there is indistinguishable from reversing the vertical axis.

  In the Thor Skyrim SE outdoor test (t76, 2026-12-20 UTC), the same game process
  at 1280×720 with TAA off and auto-skip on followed **2 → 0 → 2** as the layer
  changed from ordinary delivery (~40 fps) to 30 fps and back. Verification stayed
  enabled throughout. The two recalibrations passed on fresh windows after 600 and
  450 ms respectively, measured from the PHASE events. Detection can take longer
  because checks run after 240 eligible frames and need stationary texture.
  Rotation counts positions in a repeating pattern. It cannot measure latency or
  identify the responsible buffer queue. Keep the default lag at zero.
- `auto_flip_y=0|1` (default `1`): the direction try in `compositor/jitter_verify.h`. The layer picks the
  vertical direction of the jitter from the viewport of the scene pass. It cannot see whether the game
  turns its picture over afterwards (a scene drawn upside down into a render texture and turned in
  the final copy), and then the picture moves as labelled in x and opposite in y. The probe sees
  this in the three shifts it already solves for each window: they fit the labels with the vertical
  inverted (gain in the PASS range, at most 15 % of the shift unexplained) and do not fit the labels
  as given. Four such windows in a row, over all four start phases, log `TAA probe FLIP-Y` and
  negate the vertical label the compositor uses for that game: in the probe, in the history and in
  the resolve. The layer is left as it is. The first twelve such windows of a run count neither as
  LOW nor as DEAD, so a game with a working jitter is not switched off or held for the direction
  alone; a run that goes on longer without covering all four start phases votes as before. A PASS
  at 50 draws or more ends the try. The try is
  part of the probe, so it does not run with `auto_skip_taa=0` and `verify_jitter=0` together. The
  resolve takes its sample positions from the labels it is given (`pc.j0..j3`), not from a phase
  table, so it follows the inverted labels. Frame dumps end their record with `yflip=1` when the
  label in it is the inverted one. After DEAD the probe looks at one window per 245 frames, so a
  game that turns from a still picture to an inverted one waits about 1000 frames for the flip.
  Status: host-tested in `suite/verify_test.cpp` on synthetic pictures (the other 31 arrangements
  of lag, exchange and signs never invert); the hook compiles and runs in the host chain, where
  the scene is too small for the probe, so its flip has not run there; not yet run on a device.

### Why the temporal resolve is not running

Two small files beside the ledger carry the reason to the app as numbers. No log text is involved,
and neither changes the ledger or the `S3` line.

- `layer.state` (Linux and Android builds of the layer; `JITTER_TRIAL_SHM`'s folder). One line per
  process that loaded the layer: `L1 <CLOCK_BOOTTIME ms> <process id> <code>`, the time being when
  that process first gave that code. Written after `vkCreateDevice` and from the 500 ms settings
  tick of the present hook, when the code changed or the line is no longer in the file. A process
  rewrites the file through its own temporary file (`layer.state.<pid>.tmp`, mode 0600) and a
  rename, keeping the other processes' lines, the newest seven. A failed write is tried again at
  the next tick and never reaches the game.

  | Code | Meaning |
  |---:|---|
  | 1 | the device lacks `bufferDeviceAddress` |
  | 2 | the application declared `bufferDeviceAddress` off and its feature list cannot be copied |
  | 3 | protected queue requested |
  | 4 | legacy buffer address extension enabled |
  | 5 | sample locations: no 1x count, or no variable locations |
  | 6 | the device lacks `VK_EXT_sample_locations` |
  | 7 | `vkCreateDevice` rejected the injected features |
  | 8 | the feature list could not be allocated |
  | 9 | the uniform buffer could not be allocated |
  | 10 | `vkCmdSetSampleLocationsEXT` missing |
  | 11 | the device was not prepared for the mode now asked for |
  | 12 | created with `mode=off` and unarmed: no hooks, so it cannot follow the settings |
  | 20 | settings: `mode=off` |
  | 21 | in-game upscaler active |
  | 22 | the compositor's check named this process in `auto-skip.state` |
  | 100 | the device can jitter in the mode asked for |

  The process-wide states (21, 22, 20) come first. A device that is off and unarmed has no hooks:
  its line is written once, at `vkCreateDevice`. A process with several devices has one line,
  which follows the device that presented last.
- `hold.live` (the compositor's private build, beside `sr.live`, same publishing and mode):
  `H1 <CLOCK_BOOTTIME ms> <hold> <verdict> <low> <process id>`. `hold` is the OR of the
  `JSR_HOLD_*` bits of the frames since the last 500 ms boundary (1 UNVERIFIED, 2 DRAWS, 4 DEAD,
  8 SKIP, 16 NOPROBE, 32 SCREEN); `verdict` and `low` are the check's verdicts for the two draw
  classes (0 none, 1 PASS, 2 SKIP) and the process they belong to (0 when none is bound). It is
  written at each 500 ms boundary while frames arrive and, at most once in 100 ms, when a bit, a
  verdict or the process is new.
  A verdict outlives its game: after AUTO-SKIP the layer stops jittering, no frame is admitted,
  and the line keeps `verdict` 2 for that process.

## Summary of thorless benchmark results

Reference: 1080p 1-spp native render vs 4K SSAA truth = `18.7%` weak wire pixels, `13.91 dB` wires, `29.45 dB` whole frame.

| Pipeline (at rest, vs 4K truth) | Weak wires | Wire PSNR | Paint | Alpha cut | Deferred | Whole | Wobble RMS |
|---|---:|---:|---:|---:|---:|---:|---:|
| 540p `off` (ZeroSR Lines 4) | 23.0% | 12.22 dB | 18.58 | 21.14 | 39.54 | 24.13 dB | 0.00 |
| 540p `rgss4` (blind Lines 4) | 26.1% | 12.30 dB | 19.25 | 22.71 | 38.55 | — | **20.28** |
| **540p `rgss4` (native jitter-aware + 4-phase HUD mask)** | **8.0%** | **19.51 dB** | **27.24** | **26.34** | **44.53** | **31.46 dB** | **0.00** |
| **540p `halton8` (native jitter-aware + 4-phase HUD mask)** | **3.4%** | **20.15 dB** | **27.37** | **27.32** | **44.39** | **31.77 dB** | **0.00** |
| 540p `grid2x2` (native jitter-aware) | 16.9% | 16.39 dB | 26.98 | 26.43 | 41.63 | 30.55 dB | 0.00 |
| 720p `off` (ZeroSR Lines 4) | 18.5% | 14.34 dB | 21.63 | 23.47 | 41.22 | — | 0.00 |
| 720p `rgss4` (`lines4-bridge` + output un-jitter) | 15.9% | 15.08 dB | 23.02 | 26.22 | 42.06 | — | **11.82** |
| **720p `rgss4` (native jitter-aware)** | **5.1%** | **19.83 dB** | **28.48** | **27.87** | **44.46** | — | **0.00** |
| **720p `halton8` (native jitter-aware)** | **2.1%** | **21.41 dB** | **29.25** | **29.15** | **45.41** | — | **0.00** |

Zero-interpolation interleaving of 4× `grid2x2` (±0.25 px) 540p frames reproduces true native 1080p
at `44.89 dB` wires / `53.18 dB` paint / `46.94 dB` deferred, though `rgss4` decisively beats
`grid2x2` against 4K truth (`8.0%` vs `16.9%` weak wires) due to its Latin-hypercube sampling.

### Self-verifying 3-state classifier (fire-and-forget safety)

Purely blind 2-frame phase detection hits a hard ceiling (RGSS4 parallelogram symmetry + Nyquist
aliasing + moving foreground objects). The clean DroidDeck architecture pairs a **2-bit phase
tag** from the layer with a **per-pixel Period-K check** comparing `e1 = |I_t - I_{t-1}|` against
`eK = |I_t - I_{t-prev_same_pid}|`:

1. **State 1 (`e1 < 2, eK < 2`)**: static HUD, flat sky, 2D menu, unjittered game, or repeated Gamescope frame → pass through unshifted.
2. **State 2 (`e1 >= 2, eK < 2`)**: jittered static 3D world at rest → accumulate at exact `-P[pid]` into supersampled output.
3. **State 3 (`eK >= 2`)**: camera motion, animated foreground object, or scene cut → normal ZeroSR motion/flow path (0% ghosting).

## Live AYN Thor Silicon & DroidDeck End-to-End Verification (2026-12-16)

All four hardware gates were verified directly on the live AYN Thor (`Adreno 740`, `DD-Turnip v1.6.0` & `v1.7.0`, `DroidDeck 0.8.0085` `main at c83d4bc`, `DroidDeck-Bionic-19.1-r1`):

1. **Adreno 740 Bionic 17-case silicon suite (`jitter_harness_android`):**
   - `mode=sampleloc`: cleanly refused on Adreno 740 (`sl1x=0`).
   - `mode=viewport --flip-y`: uncovered a real `DD-Turnip v1.6.0` driver bug — 16×4 black-tile corruption across `y=0..31` (`3,328` px on `flipy_vp`, `4,608` px on `sec_vp`).
   - **`mode=spirv` (`BDA + w!=1.0`)**: `0` black pixels across all topologies (`std`, `--flip-y`, `--flip-y --secondary`, `--static-vp`, `menu2d`, `ortho3d`), `0` `kgsl` GPU faults, `0` shifted HUD pixels, bit-for-bit `max_diff = 0` vs `viewport` on 3D geometry (frames 1..4), and **`+0.007 ms`** GPU overhead (`0.197 ms` vs `0.190 ms` off).
2. **Real-game multi-engine survey (`VK_ADD_LAYER_PATH` + `VK_LOADER_LAYERS_ENABLE=VK_LAYER_THOR_jitter_trial` via `game-environment.json`, zero changes to `bionic/launch.sh`):**
   - Fixed a real-world Vulkan layer-chaining bug (`jt_GetInstanceProcAddr(VK_NULL_HANDLE, "vkCreateDevice")` returning `NULL` when stacked beneath DroidDeck's `VK_LAYER_DROIDDECK_upscale` FSR4 layer).
   - **Gloomwood (`1150760`, Unity DX11)**: `452/452` shaders patched (100%), `fmt=97` HDR 3D pass jittered (`297–298` draws/f), `fmt=43` LDR/UI & swapchain skipped, `29.8 fps` off = `29.8 fps` spirv, `0` faults.
   - **Ace Combat 7 (`502500`, UE4 DX11)**: `79/79` shaders patched (100%), `40.0 fps`, `0` faults.
   - **Deadzone: Rogue (`3228590`, UE5 DX12 / `vkd3d-proton 3.1.0` + NPU FSR4)**: `998` VS / `3,301` shaders, `2,043` pipelines, `756×424` HDR/G-buffer/depth jittered while shadow/VSM/bloom/UI passes skipped, `0` faults.
   - **Noita (`881100`, 2D OpenGL → Zink)**: `46/96` shaders patched, `60.0 fps` locked, **`0/300` passes & `0/234,900` draws jittered** (100% 2D-safe).
3. **Live Jitter-Aware DroidDeck Compositor (`compositor/jitter_sr.frag`, `compositor/jitter_sr_hook.h`, `compositor/droiddeck-c83d4bc-jitter-sr.patch`):**
   - Built `libdroiddeckwayland-c83d4bc-jitter-sr.so` (`compare_lib.py --stock` 100% ABI-interchangeable).
   - **Phase sync over Wayland + gamescope**: `0.031 px` RMS error across `41,754` live Gloomwood 3D edges at `phase_lag=0, sign=(+1,+1)`; `300/300` consecutive locked frames on Gloomwood (`100%`), `296/300` on Ace Combat 7 (`98.7%`).
   - **Adreno 740 GPU cost (`1280×720 → 1920×1080`)**: **`0.54 ms`** on Gloomwood (`+0.08 ms` over stock `SGSR`'s `0.46 ms`) and **`0.38 ms`** on Ace Combat 7.
   - **4-way real-Gloomwood comparison vs Astra ZeroSR `Grid15`**: `Grid15` sharpens spatially but remains bounded by Nyquist aliasing (lampshade-rim staircases, broken dotted crane chains); live Jitter-SR (`sigma_inv=7.0, sharp=0.40`) resolves smooth curves and continuous unbroken chains, while the zero-MV Period-4 classifier isolates the flickering campfire & water reflections as motion (State 3) and keeps 2D UI crisp.

4. **Hybrid Jitter-SR + Astra ZeroSR Grid15/20 + Global Auto-Skip (Earlier Global Trial on Thor):**
   - Exported all 4 Astra ZeroSR Grid models (`Grid15`, `Grid15Lite`, `Grid20`, `Grid20Lite`) via
     `compositor/gen_grid_weights.py` → single `43,520 B` 256-byte-aligned UBO (`grid_weights.h`)
     + 2× `RGBA16F` MRT GLSL feature passes (`grid_first.frag`, `grid_hidden.frag`) fused into
     `jitter_sr.frag` (State 1 static/HUD/2D/auto-skip = exact Astra Grid; State 2 3D at rest =
     4-phase Jitter-SR; State 3 motion = un-shifted Catmull-Rom + aligned Grid neural residual).
   - **Live Adreno 740 bit-exact `Grid15` parity**: `max_abs_diff = 1/255`, `mean_abs_diff = 0.0490/255`
     (`100.000% <= 1/255`) against `direct15/grid.py` on live Gloomwood 720p→1080p frames.
   - **Live Adreno 740 timing (`1280×720 → 1920×1080`)**: `grid=lite` (`Grid15Lite`/`Grid20Lite`,
     default) runs in `4.9–7.7 ms` (`1200 ticks/10s`, 120 Hz clean); `grid=full` (`11.7 ms` avg /
     `16.3 ms` peak, `1000 ticks/10s`) is hot-selectable in `compositor.conf` for 30/40 fps titles.
   - **3-layer Auto-Skip verified live across 3 games (0 `kgsl` faults)**:
     - **Gloomwood (`1150760`, non-TAA 3D)**: ignored 1-draw 2D studio splash (`applied_draws < 25`),
       then closed-loop 240×135 TAA probe logged `PASS pid=19694 gain=1.033 mad_same=1.07 mad_cross=9.62 edges=1385`.
     - **Deadzone: Rogue (`3228590`, UE5 DX12 + FSR4 NPU)**: instant `auto-skip: in-game upscaler active (DROIDDECK_UPSCALE); jitter disabled` (`0` shaders patched), FSR 4.1.2 Lite NPU undisturbed, compositor scaled 720p→1080p with pure `Grid15Lite`.
     - **Noita (`881100`, 2D OpenGL/Zink)**: `59.9 fps`, `0/234,751` draws jittered, pure `Grid15Lite` at `4.93 ms` avg / `6.76 ms` max (`1201 ticks/10s`).

5. **Initial 4-Quadrant GPU/NPU Architecture & Hardware Benchmark Matrix (2026-12-17, early baseline — see §6 below for the 4.1× symmetric HTP speedup, paired dual-NPU VTCM leasing, and GPU optimizations):**
   - **Workstream 1 — 3× GPU Compute Speedup + Zero-Ghosting + 540p Dynamic Resize Fix:**
     - Shared-memory compute Grid heads (`grid_head15.comp` `18×18`, `grid_head20.comp` `10×10`) write a unified `ow×oh R8_UNORM` residual (`g_res_img`), consumed by decoupled FP16 algebraic 4-tap bilinear `jitter_sr.frag`, gated by 8-frame 4-pair periodicity + 1×1 `g_cam` camera-pan fast path (`0` ghosting on camera turns).
     - Fixed the `540p` in-game resolution-change crash via unconditional `vkDeviceWaitIdle(g_dev)` on `(iw,ih,ow,oh)` change + explicit output tracking + TAA probe reset — verified **`50/50`** live `720p ↔ 540p ↔ 900p` transitions with `0` errors or `kgsl` faults.
   - **Workstream 2 — Hexagon v73 HTP Spatial SR Lane (`grid=npu`, zero silent GPU fallback):**
     - Standalone `zsr_npud` daemon serves cached opt3 8-bit `ZeroSR15` (`172 KB`, `MAE=0.126` 8-bit codes vs Astra FP32) and `ZeroSR20` (`147 KB`, `MAE=0.165`) over `@thor_jitter_zsr_npu` (`rpcmem` `SCM_RIGHTS` DMA-BUF, zero Qualcomm libs in compositor). GPU `luma_fold.comp` folds RGBA → `2×2` BT.709 luma in `0.056–0.092 ms`.
   - **Workstream 3 — Pure-Integer 4-Thread Hexagon v73 HVX Jitter-SR + `Neuron+` `ZSM1` Bridge:**
     - Single unsigned-PD FastRPC DMA-BUF arena (zero QNN HTP VTCM contention, `0` HVX floats), verified **`0 / 15,206,400`** channel errors (100% edge-to-edge bit-exact vs scalar C reference across all 3 geometries) + **`1.08 ms`** `40×23` `ZSM1` jitter-aware `Neuron+` motion adapter (`SAD(0)=4.53 → SAD(dJ)=2.40` on real Gloomwood rest; exact velocity & de-jittered warp cancellation; auto `CAM=1` pan bypass).

   | Lane / Configuration (Thor hardware, `1080p` OLED) | Resolution | Adreno 740 GPU (pan / rest) | Hexagon v73 NPU (pan / rest) | Accuracy / Quality | Best Use Case |
   |---|---|---:|---:|---|---|
   | **GPU `grid=off` + Jitter-SR** | `720p→1080p` | **`1.02 / 1.42 ms`** | `0 ms` | Rest AA + Catmull-Rom | Max GPU headroom / pairing with `Neuron+` |
   | **GPU `grid=off` + Jitter-SR** | `540p→1080p` | **`0.82 / 1.22 ms`** | `0 ms` | Rest sub-pixel wire recovery | Pairing with `Neuron+` at 120 Hz |
   | **GPU `grid=lite` + Jitter-SR** *(initial baseline)* | `720p→1080p` | **`4.11 / 4.49 ms`** | `0 ms` | `40.28 dB` match to FP32 ref (3× faster) | Balanced 60–120 Hz, NPU free for `Neuron+` |
   | **GPU `grid=lite` + Jitter-SR** *(initial baseline)* | `540p→1080p` | **`2.45 / 2.83 ms`** | `0 ms` | `22.89 → 24.89 dB` (`+1.99 dB`) | 540p handheld play + `Neuron+` 120 Hz |
   | **GPU `grid=full` + Jitter-SR** | `720p→1080p` | **`7.45 / 7.83 ms`** | `0 ms` | Full `Grid15` spatial + rest Jitter-SR | 30/40/60 fps titles with GPU margin |
   | **GPU `grid=full` + Jitter-SR** | `540p→1080p` | **`3.73 / 4.11 ms`** | `0 ms` | Full `Grid20` spatial + rest Jitter-SR | 540p quality with NPU free for `Neuron+` |
   | **NPU HTP `grid=npu` + GPU Jitter-SR** *(pre-symmetric `EDGE`)* | `540p→1080p` | **`0.95 / 1.34 ms`** | **`3.34 ms` HTP** | **`22.64 → 24.95 dB` (`+2.31 dB`)**, `MAE=0.165` | Superseded by `490 µs` symmetric HTP (§6) |
   | **NPU HTP `grid=npu` + GPU Jitter-SR** *(pre-symmetric `EDGE`)* | `720p→1080p` | **`1.18 / 1.80 ms`** | **`4.87 ms` HTP** | `ZeroSR15` `MAE=0.126` (0 lane defects) | Superseded by `781 µs` symmetric HTP (§6) |
   | **Full-NPU HVX `720p→720p` + `Neuron+` Bridge** | `720p→720p` | **`0.00 ms`** | **`1.40 / 8.75 ms` HVX** + **`1.08 ms`** bridge | **Bit-exact (`0/2.76M`)**, `SAD 4.53→2.40` | Offline HVX SR+FG co-design prototype |
   | **Full-NPU HVX `540p→1080p` + HTP `ZSR2`** | `540p→1080p` | **`0.00 ms`** | **`3.42 / 11.84 ms` HVX** (+`3.34 ms` HTP) | **Bit-exact (`0/6.22M`)**, **`25.49 dB`** | Offline HVX prototype (needs image handoff) |
   | **Full-NPU HVX `720p→1080p` + HTP `ZSR1`** | `720p→1080p` | **`0.00 ms`** | **`5.43 / 12.55 ms` HVX** (+`4.87 ms` HTP) | **Bit-exact (`0/6.22M`)** | Offline HVX prototype (needs image handoff) |
   | **`SR-GPU (lite)` + `FG-NPU (Neuron+)`** *(SR: GPU rows above; FG: bench, not a game)* | `720p/540p→1080p` | **`2.45–4.49 ms`** SR, **`0 ms`** FG | **`4.98 / 6.83 / 8.28 ms`** HVX (`1080p` ×2/×3/×4) | `neuron_fg_bench` on one Gloomwood frame shifted 8/16 px; mode 70 at ×2, mode 69 at ×3/×4; `losses=0` (2026-12-16) | See `neuron` profile in §6 |
   | **`Native / Post-Upscale` + `FG-NPU (Neuron+ 720p)`** *(FG: bench, not a game)* | `720p` | **`0 ms`** FG | **`2.46 / 3.33 / 4.01 ms`** HVX (`720p` ×2/×3/×4) | `neuron_fg_bench` on one Gloomwood frame shifted 8/16 px; mode 70 at ×2, mode 69 at ×3/×4; `losses=0` (2026-12-16) | Max NPU FG headroom at 720p |

   - The original Neuron+ owner holds VTCM throughout the session. The legacy Thor lane helper still enforces separate lanes for those binaries. The [paired owner](suite/PAIR.md) releases its allocation after each call (`ZFN_CACHE_PAIR`). `owner_stack_init.cpp` raises FastRPC's domain-3 RPC thread stack to 128 KiB (`FASTRPC_THREAD_PARAMS`) so 1080p `Compass::attempt` / `Meridian::recover` run fault-free on arbitrary 3D scenes.

6. **Combined FG/SR Integration Suite, Dual-NPU Breakthrough & Android Packaging (2026-12-17–18, `suite/`):**
   - **Per-pair VTCM leasing solves HTP ZeroSR + HVX Neuron+ coexistence ([PAIR.md](suite/PAIR.md), [TURNIP.md](suite/TURNIP.md)):**
     - `zfn_open_cached(..., ZFN_CACHE_PAIR)` leases ~8.1 MB VTCM only for each generation RPC instead of pinning it for the whole session, serialized with HTP in the compositor via a worker mutex (with live session-open/close and unacknowledged-HTP hangup guards, zero GPU fallback).
     - Exact source-matched residual selection (`B/C` lookahead, zero per-frame queue drains; costs one extra source interval, ~16.67 ms at 60 FPS) applies across paired, standalone HTP, and HTP + GPU ZeroFG paths.
     - Pre-symmetric 512-pair F1 replay ran at **`15.68 ms` median / `16.40 ms` p95** (`2/496` continuous misses; Gloomwood `13.27 ms` `0/240`).
   - **4.1× HTP ZeroSR speedup via one-cell `MIRROR_SYMMETRIC` padding ([HTP.md](suite/HTP.md)):**
     - For six 3×3 conv layers with 1-cell border, QNN `MIRROR_SYMMETRIC` (`A A B C C`) is mathematically bit-identical to `EDGE`, verified byte-for-byte across **72 RGBA images** (including 24 Neuron+ midpoints) with QNN BASIC hardware counters confirming Hexagon execution.
     - Isolated HTP wall time fell **`4,875 → 781 µs`** (720p) and **`3,355 → 490 µs`** (540p). Under concurrent paired Turnip 1.7.0 replay, blocking `graphExecute` dropped **`5.48 → 1.32 ms`** (720p) / **`3.92 → 1.01 ms`** (540p), cutting paired worker median from **`16.00 → 11.65 ms`** (`92 → 0` over 16.67 ms, 720p spatial) and **`16.19 → 12.11 ms`** (`96 → 3`, 720p jitter).
   - **Opt-in early NPU scheduling (`early_fold=1`, [SCHEDULING.md](suite/SCHEDULING.md)):**
     - Adds a Vulkan fence immediately after luma packing so HTP processes frame `N` while the GPU resolves `N−1` (default remains `0` single submission). Cut estimated ready median **`13.38 → 12.80 ms`** (720p spatial) and **`14.25 → 13.19 ms`** (720p jitter, `5 → 0` over 16.67 ms); offscreen readback rose `0.09–0.24 ms`.
   - **GPU, compositor & layer upgrades ([resolve_tests/](resolve_tests/README.md), [layer_tests/](layer_tests/README.md), [native_tests/](native_tests/README.md), [suite/droiddeck/gpu/](suite/droiddeck/gpu/README.md)):**
     - **ReallyZero direct RGBA8 output ([DIRECT.md](suite/droiddeck/gpu/DIRECT.md)):** Backport of upstream ZeroFG PR #6 (`40eee739` six-file overlay + clean-sync patch over `1e4b887c`, stock RC7 ABI pinned) saves **`118–138 µs`** FG (`110–156 µs` Grid+FG) on Thor across DD-Turnip 1.2.0-thor, 1.6.0, and 1.7.0 (max `1/255` RGB rounding, identical alpha).
     - **Bundled Turnip 25.1.0 Grid15 split-head ([gpu/README.md](suite/droiddeck/gpu/README.md)):** Splits Grid15 into two specialized dispatches (pixels 0–4 and 5–8) only on Vulkan driver ID 18 / v24.99.99, fixing silent untouched readbacks at **`1.373 ms`** (vs `4.136 ms` SSBO) while keeping single-dispatch **`0.638 ms`** on DD-Turnip 1.6/1.7.
     - **Additional shader, memory & safety gains:** Grid20 constant-tap compute head (`−23%` Lite `919.6 → 704.7 µs`, `−14%` Full `1,499 → 1,286 µs`, bit-exact); rolling motion history (`−25%` to `−32%` 720p resolve); resident SDR spatial Grid input (`−48` to `−56 µs` at 720p, [SCENE.md](resolve_tests/SCENE.md)); spatial-only (`temporal=0`) history reduction (`28.13 → 3.52 MiB` GPU / `31.64 → 7.03 MiB` HTP) + 2-slot Neuron+ real images (`49.8 → 16.6 MiB` at 1080p); optional Temporal Detail with stationary stroke & camera-turn HUD guards ([turns.md](resolve_tests/turns.md)); async Neuron+ startup (`176–183 ms → 3.5–4.5 ms` prepare stall); Vulkan 1.3 dynamic rendering + compact layer records (`424 → 12 B` per dynamic pipeline, `1,016 → 600 B` per CB); no-root offscreen `libzerogpucheck.so` Vulkan probe.
   - **Live gameplay benchmarks on Thor (`DD-Turnip 1.7.0`, `1280×720 → 1920×1080 ×2`):**
     - **Skyrim outdoors ([QUEUE.md](suite/QUEUE.md), [PRESENTATION.md](suite/PRESENTATION.md)):** `paired-40` = **`79.94/s`** (`720/720` corrections & midpoints, max 2-refresh gap); `paired-adaptive` = `81–83/s`; `paired-60` (reduced detail, spatial-only) = `114–116/s`.
     - **Pathogenic ([PATHOGENIC.md](suite/PATHOGENIC.md)):** Pathogenic 1.5.6 `paired-60` hit **`119.63–119.87/s`** (`1,914/1,920` corrections). Pathogenic 1.5.7 on DD `8283f43` (29 measured windows, temporary Godot `thread_model=1`) sustained **`59.75` game / `119.52` displayed buffers/s** over 61 s (`7,275/7,301` 1-refresh intervals, `3,625/3,625` SR corrections, `3,636/3,636` FG jobs) at **75% GPU busy** (vs **90%** for Grid Lite + ReallyZero GPU FG and **98%** for Grid Full + GPU FG). Stability with Pathogenic's default Godot rendering thread (`add_instance` exits) remains open.
   - **Android packaging & distribution ([suite/droiddeck/](suite/droiddeck/README.md)):**
     - **App-private workers (`zero_child.h`):** Signed APK executables run under the app UID over private `socketpair`s — no root daemon, no root shell, never starts cDSP.
     - **Side-by-side no-root APK (`com.droiddeck.launcher.zero`):** [DroidDeck Zero 01](suite/droiddeck/TESTING.md) (`c83d4bc`, v73, `eb9d223a…`) and [DroidDeck Zero 02](suite/droiddeck/phone/README.md) (`c83d4bc`, v73 + cross-compiled experimental **SM8850 / Hexagon v81** pending physical phone testing, `a2026772…`, published at `dd-zero-02`).
     - **Reversible Lab overlays over regular DroidDeck `0.8.0085` ([lab/README.md](suite/droiddeck/lab/README.md)):** Keeps existing Steam library and sign-in intact via checksum-pinned runtime packages (`com.droiddeck.zerolab.runtime` Lab 01 in `files/zero-lab`; `com.droiddeck.zerolab.runtime.v2` **Zero Lab 02** in `files/zero-lab-02`, supporting both **`c83d4bc`** and **`8283f43`** publisher APKs, verified `--previous-bundle` in-place upgrades, no-root `Measure 15 seconds` sampler, cold-start stale-settings parking, and instant rollback via **Updates → Lab builds → Turn off** or `install.py park`).

## Legacy standalone rooted-daemon CLI (`thor_jitter_lane.ps1` / `thor_jitter_deploy.ps1`)

The original global installation used compositor `35e2b7269b3c`, root-owned session-resident
daemons (`zsr_npud`, `neuron_npud`), and `game-environment.json`. Its backups are in
`recovery\thor_jitter_trial\20261216-pre-jitter`. Current combined FG/SR development uses the
app-private **DroidDeck Zero** and **Zero Lab 02** builds in `suite/droiddeck/` above; keep these
legacy CLI commands separate from them.

```powershell
# Unified 4-quadrant hot-switcher (auto-detects .43/.77, manages zsr_npud & neuron_npud with VTCM exclusivity)
.\scripts\thor_jitter_lane.ps1 lite -Fg neuron         # SR-GPU (GridLite + Jitter-SR) + FG-NPU (Neuron+ x2)
.\scripts\thor_jitter_lane.ps1 lite -Fg neuron -Mult 3 # SR-GPU + FG-NPU x3 (or -Mult 4, -NeuronMode 69)
.\scripts\thor_jitter_lane.ps1 off -Fg neuron          # Ultra-light SR-GPU (0.8-1.4 ms) + FG-NPU x2
.\scripts\thor_jitter_lane.ps1 disable -Fg neuron      # Stock/native scaler + FG-NPU x2 (720p or 1080p)
.\scripts\thor_jitter_lane.ps1 lite -Fg gpu            # Full GPU: SR-GPU + ZeroFG ReallyZero GPU x2
.\scripts\thor_jitter_lane.ps1 npu -Fg gpu             # SR-NPU (HTP ZeroSR) + FG-GPU (ZeroFG ReallyZero x2)
.\scripts\thor_jitter_lane.ps1 lite                    # SR-GPU + DroidDeck UI controls FG (stops NPU daemons)
.\scripts\thor_jitter_lane.ps1 lite -Split             # Live 50/50 A/B split (-States for Blue/Green/Red overlay)
.\scripts\thor_jitter_lane.ps1 disable                 # Hot-disable Jitter-SR + UI FG (stops NPU daemons)
.\scripts\thor_jitter_lane.ps1 status                  # Show live SR/FG config, hashes, zsr_npud, neuron_npud, cDSP
.\scripts\thor_jitter_lane.ps1 rollback                # Restore exact pre-trial stock APK .so & env

# Underlying deploy / build scripts
.\tools\thor-npu\ideas\jitter_trial\neuron_fg\build_neuron_fg.ps1
.\tools\thor-npu\ideas\jitter_trial\thor_jitter_deploy.ps1 -Action install -Global -GridMode lite -FgMode neuron -FgMult 2
.\tools\thor-npu\ideas\jitter_trial\npu_hvx\build_hvx.ps1
```
