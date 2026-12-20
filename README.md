# ZeroFG Neuron+

## DroidDeck Zero for Android

[**Download Zero 03 and its matching source**](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-03) · [Phone test](integration/droiddeck-dev/thor-npu/ideas/jitter_trial/suite/droiddeck/phone/README.md) · [Earlier results](integration/droiddeck-dev/LAB-ANSWERS.md#reply-to-sections-8-through-11)

The private Zero 03 APK installs alongside DroidDeck without root and includes the Skyrim jitter verification fix. With the game closed, open **Zero Lab → Checks**. Run **Test Grid Lite + ZeroFG on system GPU**, then **Test NPU SR + Neuron+**. Use **Copy test report** even if a check stops early. The paired test still needs confirmation on SM8850.

The [Zero 04 candidate](integration/droiddeck-dev/README.md) adds
separate NPU checks, faster fractional scaling on Thor and optional
Lite pacing. See the [Skyrim comparisons](integration/droiddeck-dev/thor-npu/ideas/jitter_trial/suite/SKYRIM.md)
for GPU and NPU profiles and their limits. The
[Linux build](integration/droiddeck-dev/BUILDING.md#complete-android-candidate)
produces a side-by-side APK and an optional rooted overlay for regular
DroidDeck. Use the release archive to reproduce Zero 03.
[Zero 02 sources](integration/droiddeck/README.md) remain available.

## Standalone release candidate

[**RC1 packages and test instructions**](distribution/README.md) · [Windows CLI](distribution/windows.md) · [Android integration kit](distribution/android.md) · [Mode 71 results](docs/progress/scroll/README.md)

The Windows reference can stream a complete sequence at ×2, ×3 or ×4. The Android source builds separate v73 and v81 kits with a C client and matching 720p and 1080p workers. See [validation](docs/validation.md) for the optimized HVX search and simulator results. Start with mode 69 for general footage. Mode 71 reduced severe misses on seven scrolling levels but increased them in a broader recording sweep. The [Thor comparison](docs/validation.md#thor-standalone-comparison-20-december-2026) covers standalone v73 worker calls. Both Android kits still need [integration testing](distribution/android.md#acceptance).

These are private test kits. The [source license](LICENSE.md) excludes release downloads.

## Overview

ZeroFG Neuron+ runs motion estimation and frame synthesis on Qualcomm Hexagon v73 HVX vector units. The [ZeroFG portable presenter](https://github.com/ZeroFGLabs/ZeroFG/tree/2d15f6e935aae056fabb57a8fde196475fb92a77/host/portable) uses Vulkan for input capture, buffer synchronization, postprocessing and presentation.

[Gameplay demos](examples/gameplay.md) · [Desktop examples](#desktop-examples) · [Algorithm](docs/algorithm.md) · [Build for Android](BUILD.md) · [Presenter](bench/resident/present/link/APP.md) · [Inline timing](bench/resident/present/link/INLINE.md) · [Results](RESULTS.md) · [Troubleshoot](docs/validation.md)

## Mode 70 at ×2

[**Compare mode 69 with 70**](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/mode-70-substep/Neuron-Substep-70.html) · [OpenMW and F1 scores](docs/progress/substep/README.md) · [Sampling algorithm](docs/algorithm.md#mode-70-midpoint-sampling)

Mode 70 can correct a small displacement between the two real frames before drawing the halfway image. On the desktop it changed seven of 121 OpenMW midpoints. Retrace improved. Four Heel frames got worse. The ZeroSR motion record stayed the same. The [DroidDeck worker tests](docs/validation.md#shared-search-and-camera-scratch) used mode 70 throughout. Its incremental cost over mode 69 on Thor remains unmeasured.

[**Inspect midpoint errors**](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/midpoints-v1/Neuron-Midpoints.html) · [Six OpenMW examples and full-frame scores](docs/progress/changes/README.md) · [Compare your own frames](examples/clip_quality.md#midpoint-errors-by-pixel)

[**F1 cadence report**](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/reference-v1/Neuron-F1.html) · [Measurements from 33 windows](docs/progress/reference/README.md) · [Score a recording](examples/clip_quality.md#measuring-a-recording)

## Camera acceleration in mode 69

[**Compare the outputs offline**](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/mode-69-clock/Neuron-Clock-69.html) · [OpenMW results](docs/progress/clock/README.md) · [Source timestamps](bench/resident/present/link/INLINE.md#optional-source-timestamps) · [Run a replay](examples/clip_quality.md#camera-timing)

A camera that speeds up during a turn can cover less than half the distance by the midpoint. Mode 69 uses the previous real frame intervals to estimate that difference. It needs three suitable pairs and sample times from the source. Without timing, the output matched mode 68 on all 374 desktop comparisons.

On Orbit the two inputs are frames 12 and 16. The crop shows the midpoint at frame 14. Numbers are mean absolute RGB error out of 255. Lower is better.

Mode 68 · 23.9884 | Mode 69 · 11.2477 | Withheld frame
:---:|:---:|:---:
<img src="docs/progress/clock/orbit-4-gain-68.png" width="300" alt="Orbit frame 14, mode 68"> | <img src="docs/progress/clock/orbit-4-gain-69.png" width="300" alt="Orbit frame 14, mode 69"> | <img src="docs/progress/clock/orbit-4-gain-ref.png" width="300" alt="Orbit frame 14, reference">

With timing enabled, 48 generated frames improved on average and 326 stayed unchanged. [A region on Gale](docs/progress/clock/README.md#gale-at-frame-15) got worse. The replay uses scripted camera motion and controlled intervals. Device timing and presentation still need testing.

## Camera turns and midpoint error

[**Download the offline comparison**](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/mode-68-gallery/Neuron-Turns-68.html) · [OpenMW frames and scores](docs/progress/turns/README.md) · [Controlled rolls](bench/resident/adaptive/stack/README.md#camera-rolls-at-720p)

On 92 controlled turns, mode 67 recovered four missed camera rotations that mode 66 classified as cuts. In five OpenMW sequences, the effect was smaller and mixed. The largest loss was on [Drum, frame 18](docs/progress/turns/README.md#drum-at-4). Mode 68 stops some camera fits early. Its output matched mode 67 on these tests. Device performance is unmeasured.

Half blend | Modes 67 and 68 | Original Heel frame 13
:---:|:---:|:---:
![Two railing positions](docs/progress/turns/heel2-blendwin-blend.png) | ![Interpolated railing](docs/progress/turns/heel2-blendwin-68.png) | ![Withheld reference](docs/progress/turns/heel2-blendwin-ref.png)

## 32 × 32 patch errors

[**Download the patch viewer**](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/grid-66-replay/Neuron-Patches-66.html) · [Six OpenMW replays](docs/progress/grid/README.md) · [Check a recording](examples/clip_quality.md#grid-measurements)

On Wheel ×4, mode 66 improved frame 2 overall but increased the error in one square from 115.86 to 119.74. The viewer marks that square, shows the withheld frame and reports which rendering path ran. Across these six replays the worst sampled square in each clip stayed unchanged.

## Mode 66 local motion

[**Download the offline comparison**](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/mode-66-gallery/Neuron-Mode-66.html) · [Results and regressions](docs/progress/seams/README.md) · [Blend weights](docs/algorithm.md#mode-66-local-motion)

Mode 66 changes the blend between two offset grids of motion estimates. On six OpenMW replays, nine of 86 generated frames had lower mean RGB error. The other 77 matched mode 65 exactly. This is a desktop comparison. Mode 66 is optional.

Wheel ×4, frame 18, shows the largest local improvement in this selection. [Frame 2](docs/progress/seams/README.md#wheel-frame-2) shows a regression elsewhere in the same scene.

Mode 65 · 32.4017 | Mode 66 · 32.1022 | Withheld frame
:---:|:---:|:---:
![Mode 65](docs/progress/seams/wheel4-gain-18-65.png) | ![Mode 66](docs/progress/seams/wheel4-gain-18-66.png) | ![Game reference](docs/progress/seams/wheel4-gain-18-truth.png)

## Mode 65 camera and HUD checks

[**Download the offline comparison**](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/mode-65-gallery/Neuron-Mode-65.html) · [All six replays](docs/progress/README.md#mode-65-on-openmw) · [How the fit changes](docs/algorithm.md#mode-65-camera-and-overlay-checks)

The first two comparisons show Heel ×4 at frame 10. Mode 65 recovers more of the mast here, but the [sky at the left edge](docs/progress/README.md#sky-at-the-left-edge) gets worse. Lower mean absolute RGB error is better.

Mode 64 · 84.1090 | Mode 65 · 46.0384 | Reference
:---:|:---:|:---:
<img src="docs/progress/heel4-gain-10-64.png" width="300" alt="Heel frame 10, mode 64"> | <img src="docs/progress/heel4-gain-10-65.png" width="300" alt="Heel frame 10, mode 65"> | <img src="docs/progress/heel4-gain-10-truth.png" width="300" alt="Heel frame 10, withheld render">

The scalar desktop replay improved 18 of 86 generated frames, matched 65 exactly and regressed on three. Mode 65 is opt-in. The timing results for earlier builds do not establish its cost on Hexagon.

On [92 controlled camera paths](bench/resident/adaptive/stack/README.md#mode-65-rotation-results), mode 65 reduced motion error on eight pairs. The upscaled result still regressed slightly on average across the eight affected paths. Both modes reset once during a continuous reversal.

## Mode 64 projection and HUD tests

[**Download the offline comparison**](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/mode-64-gallery/Neuron-Mode-64.html) · [OpenMW crops and scores](docs/progress/README.md#mode-64-on-openmw) · [OpenArena grid measurements](docs/progress/mode-64-study.md) · [Clip verification](examples/clip_quality.md)

Mode 64 varies the sampling weights within each eight-pixel strip. On this Ebonheart turn at ×4, the diagonal rigging has fewer gaps. The [Balmora HUD edge](docs/progress/README.md#balmora-hud-edge) shows a regression.

Mode 63 · 8.1037 | Mode 64 · 4.8402 | Withheld frame 6
:---:|:---:|:---:
<img src="docs/progress/drum-rig-6-63.png" width="304" alt="Ebonheart rigging, mode 63"> | <img src="docs/progress/drum-rig-6-64.png" width="304" alt="Ebonheart rigging, mode 64"> | <img src="docs/progress/drum-rig-6-truth.png" width="304" alt="Ebonheart rigging, game render">

Across 2,196 withheld OpenArena frames, 972 had lower mean RGB error and four had higher error. The 32-pixel boundary peaks fell but remain visible in the measurements. These are desktop results. Mode 64 stays opt-in.

## Mode 63 camera rotation tests

[**OpenMW comparisons**](docs/progress/README.md) · [Earlier viewer](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/mode-63-gallery/Neuron-Mode-63.html) · [False cuts](docs/progress/README.md#false-cuts-on-continuous-turns) · [Compare six recordings](examples/gameplay.md#compare-modes-61-and-62)

Mode 63 adds two searches for wide turns with camera roll. It stays opt-in. On the 720p Balmora turn at ×4 it used the camera fit on three of five intervals, up from one in mode 62. Mean RGB error across all 15 generated frames fell from **5.28 to 4.32**.

Mode 62 | Mode 63 | Withheld frame 2
:---:|:---:|:---:
<img src="docs/progress/dive-east-2-62.png" width="304" alt="Two diagonal seams in the upper wall"> | <img src="docs/progress/dive-east-2-63.png" width="304" alt="A single seam and more surface detail"> | <img src="docs/progress/dive-east-2-truth.png" width="304" alt="The original game render">

The crop shows the largest local improvement on the first pair. [Another part of the same frame](docs/progress/README.md#mode-63-on-the-same-routes) got slightly worse. At Khuul, mode 63 still missed three continuous turns at ×4. The [decision trace](docs/progress/decisions.json) records each pair. These are scalar desktop results. Device timing and image quality remain open.

Across [7,360 predictions from recordings](docs/progress/mode-63-study.md#recorded-gameplay), mean error changed from 5.7183 to 5.7157. The [wide-angle tests](docs/progress/mode-63-study.md#square-boundaries) show why square patches can remain visible when average error falls.

## Motion export for ZeroSR

The [720p handoff test](bench/resident/adaptive/stack/README.md) checks whether ZeroSR can reuse the same motion at ×2, ×3 and ×4. On one simulated camera roll, [mode 63](bench/resident/adaptive/stack/README.md#mode-63-timing) exported motion with **55.7%** of pair cycles left at ×3 and **63.1%** at ×4. The simulator ran the producer alone. Concurrent execution on the handheld remains unmeasured. See the [Thor producer measurements](integration/droiddeck-dev/LAB-ANSWERS.md#the-shared-motion-record-on-the-npu) and the [mode 70 replay with ZeroSR](integration/droiddeck-dev/BUILDING.md#shared-motion-bench).

## Motion estimator

![An exploded view of three sources of motion. A train passes in front of a city while a heads-up display stays fixed.](docs/figures/layers.svg)

The train and skyline move at different speeds behind a fixed HUD. A single tile can contain pixels from all three layers. Neuron+ estimates candidate displacements from the two input images, then selects a motion for each region.

The estimator uses integer patch matching for local motion and floating-point math for camera fitting.

| Modes | Changes |
|---|---|
| 50–54 | [Camera rotation](docs/algorithm.md#camera-rotation-estimation), [integer scrolling](docs/algorithm.md#scrolling-and-large-turns) in 53 and wider search for fast turns in 54 |
| 55–57 | Local translation for parallax and compressed input, small foreground objects and repeated textures |
| 58–60 | [Steep turns](docs/algorithm.md#steep-turns-and-narrow-lenses) with finer projection strips, [falling objects](examples/README.md#falling-foreground-object) and [diagonal turns behind overlays](docs/algorithm.md#diagonal-turns-and-overlays) |
| 61 | [Integer scrolling independent of display timing](docs/algorithm.md#scrolling-and-large-turns) and [larger diagonal turns](docs/algorithm.md#large-diagonal-turns) behind fixed reticles |
| 62 | [Camera roll and tile boundary checks](docs/algorithm.md#camera-roll-and-layer-boundaries), fixed overlays during fast turns and revised cut detection. [Turn and roll test](examples/README.md#diagonal-turns-with-a-fixed-meter) |
| 63 | [Wide turns with fixed overlays](docs/algorithm.md#wide-turns-with-fixed-overlays) and a second camera search. [Controlled rotations](RESULTS.md#mode-63-on-wide-turns) |
| 64 | [Fractional strip sampling](docs/algorithm.md#projection-within-strips), repeated HUD edges and camera refinement. [Tests](RESULTS.md#mode-64-projection-and-fixed-details) |
| 65 | [Low overlap and fixed overlays](docs/algorithm.md#mode-65-camera-and-overlay-checks). [OpenMW comparisons](docs/progress/README.md#mode-65-on-openmw) |
| 66 | [Local motion near tile boundaries](docs/algorithm.md#mode-66-local-motion). [OpenMW comparisons](docs/progress/seams/README.md) |
| 67 | [Wide camera turns and roll recovery](docs/algorithm.md#mode-67-camera-recovery). [Rendered phases and motion records](bench/resident/adaptive/stack/rolls-68.csv) |
| 68 | [Early exit for stalled fits](docs/algorithm.md#mode-68-refinement). [Desktop results](docs/progress/turns/README.md) |
| 69 | [Camera acceleration with source timestamps](docs/algorithm.md#mode-69-source-timing). [Replay results](docs/progress/clock/README.md) |
| 70 | [Subpixel correction for a single midpoint](docs/algorithm.md#mode-70-midpoint-sampling). [Desktop comparisons](docs/progress/substep/README.md) |
| 71 | [Second motion on scrolling layers and repeated textures](docs/algorithm.md#mode-71-scrolling-foregrounds). [Held-out results](docs/progress/scroll/README.md) |

In the standalone engine, modes 56–71 are opt-in experiments. The comparisons above for modes 63 and 64 ran on the desktop. Use matching client and worker builds. The estimator requires no trained weights. ReallyZero serves as the GPU reference.

| Configuration | Details |
| --- | --- |
| Output cadence | ×2, ×3 and ×4, producing one, two or three intermediate images per source pair |
| Image sizes | 1280×720 and 1920×1080, with a separate worker build for each |
| Android boundary | A borrowed Vulkan device, a separate FastRPC owner and linear RGBA8 output buffers |
| Hardware evidence | AYN Thor with DD-Turnip 1.2.0, 1.4.2 and 1.5.0. Other device and driver combinations need qualification. |

## Desktop examples

The [gameplay player](examples/gameplay.md) compares modes 61 and 62 or 43 and 46 at ×2, ×3 and ×4. It supports frame stepping, synchronized split views and lossless crops of the largest local changes.

### Single-pair replay

The example generates a moving skyline behind a stationary overlay. It gives the estimator just the two endpoints, then compares its predictions against the withheld intermediate images. Run from the repository root on Linux or WSL with a C++17 compiler. The example needs no Android device or SDK.

```sh
mkdir -p build
g++ -std=c++17 -O2 examples/pair.cpp -o build/pair
build/pair 38 4 build/filtered
build/pair 40 4 build/strokes
```

Open `build/filtered/index.html` and `build/strokes/index.html`. Compare phase 2/4 at the center of the ring and along the ticks below it. Use a fresh output directory for every run. The [example guide](examples/README.md) also explains how to use your own frame pair.

At the midpoint, mean absolute RGB error falls from 0.955 to 0.948 out of 255. In the 32 × 32 crosshair tile, the number of pixels with large errors falls from 120 to 18.

![The fixed crosshair is on the right. Mode 38 leaves a cross of errors to the left. Mode 40 cuts the tile’s large errors from 120 pixels to 18.](docs/figures/pixels.svg)

The error maps mark large differences from the reference at left. Mode 38 places a second crosshair 24 pixels left of the original, matching the skyline displacement. Mode 40 removes most of this ghost. Both maps retain a thin mark at the top.

[Tile counts and reproduction steps](examples/README.md#midpoint-error-map) · [Stationary edge handling](docs/algorithm.md#mode-guide)

## Frame processing and buffer ownership

1. **Vulkan** waits for the real inputs. It captures A and B on a new sequence and only C when the next pair reuses B.
2. **Hexagon** estimates motion for the pair. At ×4 it samples the trajectories at ¼, ½ and ¾ and writes three output images into shared buffers.
3. **The presenter** polls for completion, acquires the images for sampling and releases each slot after its last reader retires. The [polling patch](BUILD.md#presenter) is required.

On Thor, a competing GPU job completed 12.9–43.7% more work with mode 37 across six settings. A separate test of mode 38 across 135 recorded cases measured mean RGB errors of 2.613 for Neuron+ and 2.615 for ReallyZero. The difference varied by clip and multiplier. [Test conditions and limitations](RESULTS.md)

## Contributing

| Task | Reference | Check |
| --- | --- | --- |
| Improve motion, occlusion or HUD stability | [Frame processing](docs/algorithm.md) and [compare modes](docs/algorithm.md#mode-guide) | `bash examples/check.sh` and `bash check.sh` |
| Integrate the generator with the host | [Build the client](BUILD.md#android-client) and review the [callback lifecycle](bench/resident/present/link/APP.md) | Verify polling, reader retirement and clean shutdown |
| Optimize DSP memory use | [720p vs 1080p](docs/algorithm.md#1080p-memory-schedule) and [band processing](bench/resident/adaptive/bands.h) | Compare whole-frame and windowed output at both heights |
| Measure offload or investigate a failed run | [Replay and diagnostics](docs/validation.md) | Report driver, timing window, delivered images and failure cases |

For visual defects, include the input pair, mode and failing phase. For performance changes, include matched workload results and the number of real frames delivered. Presenter changes should describe how the host detects completion.

**Documentation artwork.** Edit the [SVG figures](docs/figures/) and [tile chart](docs/skyline.svg) directly. Keep image-generator output and rendered previews out of the repository. For measurements, include the inputs and settings so another contributor can check the figure.

The project's own source is under [Apache-2.0 OR GPL-2.0-or-later](LICENSE.md). Weights, pictures and release downloads are outside that license. SDKs, drivers, binaries and recordings are external. See [upstream credit and licensing](NOTICE.md).
