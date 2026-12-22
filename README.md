# ZeroFG Neuron+

ZeroFG Neuron+ runs motion estimation and frame synthesis on Qualcomm Hexagon HVX vector units, pairing with the [ZeroFG portable presenter](https://github.com/ZeroFGLabs/ZeroFG/tree/2d15f6e935aae056fabb57a8fde196475fb92a77/host/portable) over Vulkan for capture, synchronization, postprocessing, and presentation.

[Algorithm](docs/algorithm.md) · [Build for Android](BUILD.md) · [Results](RESULTS.md) · [Validate & troubleshoot](docs/validation.md) · [Presenter](bench/resident/present/link/APP.md) · [Inline timing](bench/resident/present/link/INLINE.md) · [Gameplay demos](examples/gameplay.md)

## DroidDeck Zero for Android

[**Download Zero 04 (no-root APK, rooted Lab 02 ZIP, and source)**](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-04) · [Phone test (no root)](integration/droiddeck-dev/thor-npu/ideas/jitter_trial/suite/droiddeck/phone/README.md) · [Lab 02 overlay (root)](integration/droiddeck-dev/thor-npu/ideas/jitter_trial/suite/droiddeck/lab/README.md) · [Earlier results](integration/droiddeck-dev/LAB-ANSWERS.md#reply-to-sections-8-through-11)

The private **Zero 04** pre-release ships both tester targets from the same signed runtime:
- **No root:** `DroidDeck-Zero-04-arm64.apk` installs alongside DroidDeck with its own data (`com.droiddeck.launcher.zero`, report ID `8283f43 / 0548cfd8c0`). With the game closed, open **Zero Lab → Checks**, run the individual NPU/GPU checks and **Test NPU SR + Neuron+**, and use **Copy test report** even if a check stops early.
- **Rooted:** `Zero-Lab-02-8283f43.zip` installs as an overlay onto regular DroidDeck `8283f43`, keeping your existing library, sign-in, and settings.

Zero 04 adds separate NPU checks, faster fractional scaling on Thor, optional Lite pacing, Neuron+ foreground viewmodel protection during camera turns, outdoor phase-lag auto-lock (`RGSS4` + `GRID2X2`), YCoCg/Karis Soft-4× foliage resolve with a 2D isotropic Grid/NPU damper, and an `80×45` GPU optical-flow TSR stage for TAA-less jittered games. See the [Zero 04 guide](integration/droiddeck-dev/README.md) and [Skyrim comparisons](integration/droiddeck-dev/thor-npu/ideas/jitter_trial/suite/SKYRIM.md) for profiles and limits. The [Linux build](integration/droiddeck-dev/BUILDING.md#complete-android-candidate) at tag `dd-zero-04` builds both packages. [Zero 03](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-03) and [Zero 02 sources](integration/droiddeck/README.md) remain available for comparison.

### Newer than the download: one accumulator

The source replaces that TSR with one recursive, jitter-aware accumulator and builds for DroidDeck `0525a46`. No release contains this yet. **[How ZeroSR adds up frames](integration/droiddeck-dev/thor-npu/ideas/jitter_trial/TEMPORAL.md)** explains it with drawings and pictures: how the motion is found, when history is trusted, what it costs and where it still fails.

![Crops of a railing and of spruce needles at rest: the game's frame, spatial only, the accumulator and the true picture.](integration/droiddeck-dev/thor-npu/ideas/jitter_trial/figures/still.png)

*Rendered test scenes, camera at rest. In fast motion the accumulator is close to the spatial picture.*

## Standalone release candidate

[**RC1 packages and test instructions**](distribution/README.md) · [Windows CLI](distribution/windows.md) · [Android integration kit](distribution/android.md) · [Mode 71 results](docs/progress/scroll/README.md)

The Windows reference streams a complete sequence at ×2, ×3, or ×4. The Android source builds separate v73 and v81 kits with a C client and matching 720p and 1080p workers. Start with **mode 69** for general footage; **mode 71** improved seven scrolling levels but added severe misses in a broader recording sweep. See [validation](docs/validation.md) and the [Thor comparison](docs/validation.md#thor-standalone-comparison-20-december-2026). Both Android kits still need [integration testing](distribution/android.md#acceptance).

These are private test kits. The [source license](LICENSE.md) excludes release downloads.

## Recommended defaults (Pareto frontier)

Mode numbers are cumulative experiment labels, not a strict quality ranking. Choose from the frontier below; use matching client and worker builds. The estimator requires no trained weights; ReallyZero is the GPU reference.

| Mode | Role | Use when | Key evidence / tradeoff |
|---|---|---|---|
| **70** | DroidDeck Zero default | Paired gameplay and ×2 midpoint accuracy on steady cadence | Cumulative improvements through 68, optional timing from 69, plus ×2 subpixel correction (`×3`/`×4` match 69 on 1,188/1,188 F1 targets). On 120 fps F1 windows: **367/384** regular midpoints improved, **141/264** three-picture cadence midpoints regressed; on 121 OpenMW midpoints: 3 better, 4 worse, 114 tied. Incremental cost over 69 on Thor remains unmeasured. |
| **69** | Standalone RC1 default | General footage, uneven/repeating cadences, or isolating source-timestamp acceleration | Matches 68 byte for byte without timestamps (374/374 desktop comparisons). With timestamps, improved 48/374 OpenMW frames (326 unchanged); camera shake regressed 38 frames. |
| **71** | Experimental ×2 scrolling opt-in | Side-scrolling games with repeated textures | Reduced severe misses on seven held-out scrolling levels, but increased them in a broader recording sweep ([results](docs/progress/scroll/README.md)). |
| **46** | Latest overlay-protected mode with Thor contention data | Reproducing measured on-device GPU headroom with HUD protection | +12.7% to +46.4% competing GPU throughput vs ReallyZero on AYN Thor (3.54 ms higher real-frame age at 720p ×4 only); 0 regressions on overlay controls. |
| **38** | General-quality baseline with Thor pair timings | Lightweight quality/timing comparisons | 2.613 vs ReallyZero 2.615 MAE across 135 recorded clips (2,700 withheld frames); 3.44–12.84 ms warm pair on Thor. |
| **37** | `consumer.cpp` client default | Reproducing the standalone presenter baseline | +12.9% to +43.7% competing GPU throughput vs ReallyZero on Thor. |

| Configuration | Details |
| --- | --- |
| Output cadence | ×2, ×3, and ×4 (one, two, or three intermediate images per source pair) |
| Image sizes | 1280×720 and 1920×1080 (one compiled worker per height) |
| Shared motion (ZeroSR) | 720p only, experimental; modes 64–70 share the 7,392-byte record. See [Thor producer measurements](integration/droiddeck-dev/LAB-ANSWERS.md#the-shared-motion-record-on-the-npu) and the [mode 70 replay with ZeroSR](integration/droiddeck-dev/BUILDING.md#shared-motion-bench). |
| Android boundary | Borrowed Vulkan device, separate FastRPC owner, and linear RGBA8 output buffers |
| Hardware evidence | AYN Thor (Hexagon v73) with DD-Turnip 1.2.0, 1.4.2, and 1.5.0; DroidDeck tests also used 1.7.0. Other devices/drivers need qualification. |

## Latest evidence (modes 70, 69, and 46)

- **Mode 70 at ×2:** [Interactive viewer](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/mode-70-substep/Neuron-Substep-70.html) · [OpenMW & F1 scores](docs/progress/substep/README.md) · [Algorithm](docs/algorithm.md#mode-70-midpoint-sampling) · [F1 cadence report](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/reference-v1/Neuron-F1.html) ([details](docs/progress/reference/README.md)).
- **Mode 69 camera acceleration:** [Interactive viewer](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/mode-69-clock/Neuron-Clock-69.html) · [OpenMW results](docs/progress/clock/README.md) · [Source timestamps](bench/resident/present/link/INLINE.md#optional-source-timestamps).

Orbit, frames 12 → 16, midpoint frame 14 (mean absolute RGB error out of 255, lower is better):

Mode 68 · 23.9884 | Mode 69 · 11.2477 | Withheld frame
:---:|:---:|:---:
<img src="docs/progress/clock/orbit-4-gain-68.png" width="300" alt="Orbit frame 14, mode 68"> | <img src="docs/progress/clock/orbit-4-gain-69.png" width="300" alt="Orbit frame 14, mode 69"> | <img src="docs/progress/clock/orbit-4-gain-ref.png" width="300" alt="Orbit frame 14, reference">

- **Thor GPU contention (modes 46 and 37):** in matched runs with a competing 720p ReallyZero workload, mode 46 raised competing throughput by **12.7–46.4%** across six settings (`720p/1080p ×2–×4`); mode 37 raised it **12.9–43.7%**. See [RESULTS.md](RESULTS.md#gpu-contention).

## Desktop examples

The [gameplay player](examples/gameplay.md) compares modes side by side at ×2, ×3, and ×4 with split views and crops. For a dependency-free single-pair check (Linux/WSL, C++17):

```sh
mkdir -p build
g++ -std=c++17 -O2 examples/pair.cpp -o build/pair
build/pair 38 4 build/filtered
build/pair 40 4 build/strokes
```

Open `build/filtered/index.html` and `build/strokes/index.html` (use a fresh output directory per run). See the [example guide](examples/README.md) for using your own frame pair.

## Frame processing and buffer ownership

1. **Vulkan** waits for the real inputs (captures A and B on a new sequence, then only C when reusing B).
2. **Hexagon** estimates motion per pair and writes intermediate images (`¼, ½, ¾` at ×4) into shared linear RGBA8 buffers.
3. **The presenter** polls completion, acquires images for sampling, and releases each slot after its last reader retires. The [polling patch](BUILD.md#presenter) is required.

## Superseded mode lineage

Intermediate modes are folded into modes **69** and **70**; their records remain for regression analysis and reproducibility:

| Modes | What they added | Archive |
|---|---|---|
| 67–68 | Wide camera turn/roll recovery and early exit for stalled fits | [Turns viewer](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/mode-68-gallery/Neuron-Turns-68.html) · [details](docs/progress/turns/README.md) |
| 65–66 | Low-overlap/overlay checks and seam blending between dual grids | [Mode 66](docs/progress/seams/README.md) · [patch viewer](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/grid-66-replay/Neuron-Patches-66.html) · [mode 65](docs/progress/README.md#mode-65-on-openmw) |
| 63–64 | Wide rolling-turn searches and fractional strip sampling | [Mode 64 study](docs/progress/mode-64-study.md) · [mode 63 study](docs/progress/mode-63-study.md) |
| 50–62 | Camera rotation, scrolling, parallax, repeating textures, steep/diagonal turns, roll, and cut checks | [Algorithm](docs/algorithm.md#mode-guide) · [results](RESULTS.md) |
| 39–49 | Stationary strokes, two-surface/cut separation, stripe disambiguation, overlay protection | [Midpoint viewer](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/midpoints-v1/Neuron-Midpoints.html) · [details](docs/progress/changes/README.md) |

## Contributing

| Task | Reference | Check |
| --- | --- | --- |
| Improve motion, occlusion, or HUD stability | [Algorithm](docs/algorithm.md) and [mode guide](docs/algorithm.md#mode-guide) | `bash examples/check.sh` and `bash check.sh` |
| Integrate client with host | [Build](BUILD.md#android-client) and [callback lifecycle](bench/resident/present/link/APP.md) | Verify polling, reader retirement, and clean shutdown |
| Optimize DSP memory use | [1080p memory schedule](docs/algorithm.md#1080p-memory-schedule) and [bands.h](bench/resident/adaptive/bands.h) | Compare whole-frame and windowed output at both heights |
| Measure offload or debug a failed run | [Validation and diagnostics](docs/validation.md) | Report driver, timing window, delivered images, and failures |

Edit the [SVG figures](docs/figures/) and [tile chart](docs/skyline.svg) directly; keep generated previews out of Git.

The project's own source is under [Apache-2.0 OR GPL-2.0-or-later](LICENSE.md). Weights, pictures, and release downloads are outside that license. SDKs, drivers, binaries, and recordings are external. See [NOTICE.md](NOTICE.md).
