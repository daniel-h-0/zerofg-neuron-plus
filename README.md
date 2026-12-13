# ZeroFG Neuron+

**Frame generation on Qualcomm Hexagon for [ZeroFG’s portable presenter](https://github.com/hy300leosquizz-ctrl/ZeroFG/tree/2d15f6e935aae056fabb57a8fde196475fb92a77/host/portable).** Neuron+ moves motion estimation and image synthesis onto the v73 HVX vector units so the game has more GPU time. Vulkan captures the inputs, synchronizes ownership, postprocesses and presents the results.

[Try the example](#try-it-on-a-desktop) · [How it works](docs/algorithm.md) · [Build for Android](BUILD.md) · [Integrate](bench/resident/present/link/APP.md) · [Results](RESULTS.md) · [Troubleshoot](docs/validation.md)

The estimator uses integer image processing and explicit motion and visibility decisions. It needs no trained weights. ReallyZero is the GPU reference for comparisons. The current code is an experimental backend and test harness for collaborators.

| Supported in this snapshot | Details |
| --- | --- |
| Output cadence | ×2, ×3 and ×4, producing one, two or three intermediate images per source pair |
| Image sizes | 1280×720 and 1920×1080, with a separate worker build for each |
| Android boundary | A borrowed Vulkan device, a separate FastRPC owner and linear RGBA8 output buffers |
| Hardware evidence | AYN Thor with DD-Turnip 1.2.0, 1.4.2 and 1.5.0. Other device and driver combinations need qualification. |

## Try it on a desktop

The example generates a moving skyline behind a stationary overlay. It gives the estimator just the two endpoints, then compares its predictions against the withheld intermediate images. Run from the repository root on Linux or WSL with a C++17 compiler. The example needs no Android device or SDK.

```sh
mkdir -p build
g++ -std=c++17 -O2 examples/pair.cpp -o build/pair
build/pair 38 4 build/filtered
build/pair 40 4 build/strokes
```

Open `build/filtered/index.html` and `build/strokes/index.html`. Compare phase 2/4 at the center of the ring and along the ticks below it. Use a fresh output directory for every run. The [example guide](examples/README.md) also explains how to use your own frame pair.

**Why inspect individual tiles?** In this example the mean absolute RGB error across the full midpoint image moves from 0.955 to 0.948 on a 0–255 scale. One tile beside the crosshair goes from 120 large misses to 18. The chart counts pixels off by at least 32 in any RGB channel within a fixed region around the overlay.

![Midpoint error counts in the same 110 tiles around the overlay. Mode 38 has 2,076 large misses. Mode 40 has 1,919.](docs/skyline.svg)

[Reproduce the chart and read its limits](examples/README.md#reading-the-error-map) · [See how the estimator treats stationary strokes](docs/algorithm.md#mode-guide)

## What runs where

1. **Vulkan** waits for the real inputs. It captures A and B on a new sequence and only C when the next pair reuses B.
2. **Hexagon** estimates motion for the pair. At ×4 it samples the trajectories at ¼, ½ and ¾ and writes three output images into shared buffers.
3. **The presenter** polls for completion, acquires the images for sampling and releases each slot after its last reader retires. The [polling patch](BUILD.md#presenter) is required.

Two prior experiments motivate this work. With **mode 37** generating frames on Thor, a competing GPU job completed 12.9–43.7% more work across the six tested settings. With **mode 38**, mean RGB error on 135 recorded game cases was 2.613 versus ReallyZero’s 2.615. The throughput figures measure the second job. The small quality difference varies by clip and multiplier. [Read the methods and limitations](RESULTS.md) before extrapolating to gameplay.

## Where to start contributing

| Goal | First stop | Check |
| --- | --- | --- |
| Improve motion, occlusion or HUD stability | [Walk through a pair](docs/algorithm.md) and [compare modes](docs/algorithm.md#mode-guide) | `bash examples/check.sh` and `bash check.sh` |
| Integrate the generator with the host | [Build the client](BUILD.md#android-client) and review the [callback lifecycle](bench/resident/present/link/APP.md) | Verify polling, reader retirement and clean shutdown |
| Optimize DSP memory use | [720p vs 1080p](docs/algorithm.md#why-1080p-uses-a-different-schedule) and [band processing](bench/resident/adaptive/bands.h) | Compare whole-frame and windowed output at both heights |
| Measure offload or investigate a failed run | [Replay and diagnostics](docs/validation.md) | Report driver, timing window, delivered images and failure cases |

The most useful feedback now is a difficult frame pair with an exact failing phase, a simpler way to represent completion in the presenter, or a matched workload comparison with real frame delivery counts.

SDKs, drivers, binaries and recordings are external. See [upstream credit and licensing](NOTICE.md).
