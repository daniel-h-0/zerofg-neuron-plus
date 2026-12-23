# Early reconstruction experiments

These notes preserve the original desktop and Thor measurements and the
tools used for them. The Windows commands, release names and device state
below belong to those runs. For current Android builds and the paired
NPU path, see the [integration guide](suite/README.md). Do not run the
old deployment commands against a Zero Lab installation. The temporal resolve
described here is no longer the default: since 2026-12-21 ZeroSR uses a
recursive accumulator ([temporal bench](truth/README.md)).

## Desktop comparison of jitter methods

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

The prototype instead used a two-bit phase label and a per-pixel
comparison over the jitter period. See the measurements below.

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
| [`suite/droiddeck/`](suite/droiddeck/README.md) | Android controls, gameplay sampling and private workers shared by the [standalone app](suite/droiddeck/phone/README.md) and the [Zero Lab 02 overlay](suite/droiddeck/lab/README.md). Includes the [offscreen GPU check](suite/droiddeck/gpu/README.md). |
| `layer_tests/` | Multi-GPU, Lavapipe sync-validation, Turnip replay, Vulkan 1.3 dynamic rendering, static-viewport, cadence, and CPU/memory cost tests for `VK_LAYER_THOR_jitter_trial` |
| `native_tests/` | Host socket protocol, SR service, Grid worker ownership, direct-R8 cell, Lavapipe Neuron+ queue, `early_fold`, private child launch, and ARM64 NEON unfold verification suites |
| `resolve_tests/` | Shader SPIR-V parity (`check.py`), 304-case resolve/rolling/Temporal Detail/HUD-stroke/camera-turn/scene-input/Grid20 pixel & Turnip timestamp suites |
| `thor_jitter_deploy.ps1` | Legacy rooted-daemon install/enable/status/disable/rollback helper for the earlier `35e2b7269b3c` DroidDeck global setup (`-GridMode`, `-FgMode`, `-FgMult`, `-NeuronMode`, `-NpuSync`, `-NoTaaSkip`) |

## Original Windows build and PC verification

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

## Desktop benchmark results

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

### Three-state classifier

Purely blind 2-frame phase detection hits a hard ceiling (RGSS4 parallelogram symmetry + Nyquist
aliasing + moving foreground objects). The clean DroidDeck architecture pairs a **2-bit phase
tag** from the layer with a **per-pixel Period-K check** comparing `e1 = |I_t - I_{t-1}|` against
`eK = |I_t - I_{t-prev_same_pid}|`:

1. **State 1 (`e1 < 2, eK < 2`)**: static HUD, flat sky, 2D menu, unjittered game, or repeated Gamescope frame → pass through unshifted.
2. **State 2 (`e1 >= 2, eK < 2`)**: jittered static 3D world at rest → accumulate at exact `-P[pid]` into supersampled output.
3. **State 3 (`eK >= 2`)**: camera motion, animated foreground object, or scene cut → normal ZeroSR motion/flow path (0% ghosting).

## Early Thor and DroidDeck tests (2026-12-16 and 17)

The early tests ran on the AYN Thor (`Adreno 740`, `DD-Turnip v1.6.0` & `v1.7.0`, `DroidDeck 0.8.0085` `main at c83d4bc`, `DroidDeck-Bionic-19.1-r1`):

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
   - Built `libdroiddeckwayland-c83d4bc-jitter-sr.so` (`compare_lib.py --stock` passed the ABI comparison).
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

5. **Initial GPU and NPU tests on 2026-12-17**
   - **GPU scaling and resolution changes**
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

   - The original Neuron+ owner holds VTCM throughout the session. The legacy Thor lane helper still enforces separate lanes for those binaries. The [paired owner](suite/PAIR.md) releases its allocation after each call (`ZFN_CACHE_PAIR`). `owner_stack_init.cpp` raises FastRPC's domain-3 RPC thread stack to 128 KiB (`FASTRPC_THREAD_PARAMS`) so 1080p `Compass::attempt` / `Meridian::recover` completed the tested 3D scenes.

## Integration after the original trials

Per-pair VTCM leasing later enabled simultaneous use of the two engines.
See [the paired worker](suite/PAIR.md), [HTP results](suite/HTP.md),
[GPU changes](suite/droiddeck/gpu/DIRECT.md) and the
[Android host guide](suite/droiddeck/README.md) for maintained results.

## Retired deployment

The original global Thor installation used compositor `35e2b7269b3c`,
root-owned `zsr_npud` and `neuron_npud` processes and `game-environment.json`.
The Thor workspace stores rollback material under
`recovery/thor_jitter_trial/20261216-pre-jitter`. The
`thor_jitter_lane.ps1` and `thor_jitter_deploy.ps1` scripts target that
installation. Current builds keep the workers and settings in app storage.
