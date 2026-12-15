# ZeroFG Neuron+

**Frame generation on Qualcomm Hexagon for [ZeroFG’s portable presenter](https://github.com/hy300leosquizz-ctrl/ZeroFG/tree/2d15f6e935aae056fabb57a8fde196475fb92a77/host/portable).** Neuron+ moves motion estimation and image synthesis onto the v73 HVX vector units so the game has more GPU time. Vulkan captures the inputs, synchronizes ownership, postprocesses and presents the results.

[Gameplay demos](examples/gameplay.md) · [Try the example](#try-it-on-a-desktop) · [How it works](docs/algorithm.md) · [Build for Android](BUILD.md) · [Presenter](bench/resident/present/link/APP.md) · [Inline timing](bench/resident/present/link/INLINE.md) · [Results](RESULTS.md) · [Troubleshoot](docs/validation.md)

## Mode 62 • a rolling camera

[**Inspect six OpenMW comparisons**](docs/progress/README.md) · [Download the offline viewer](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/mode-62-gallery/Neuron-Compare.html) · [See a false cut](docs/progress/README.md#why-the-last-example-fails) · [Compare six recordings](examples/gameplay.md#compare-modes-61-and-62)

Follow the cable over the roof. The renderer received frames 8 and 10. The picture on the right is the actual frame 9 held out of the input.

Mode 61 | Mode 62 | Game render
:---:|:---:|:---:
<img src="docs/progress/wheel-61.png" width="304" alt="Repeated patches on a rolling view of Khuul"> | <img src="docs/progress/wheel-62.png" width="304" alt="A continuous cable against a single roof"> | <img src="docs/progress/wheel-truth.png" width="304" alt="The withheld game frame">

Across this 720p turn the mean RGB error fell from **13.69 to 2.85** at ×2. At ×4 it rose from **25.33 to 26.67**. The [decision trace](docs/progress/decisions.json) shows which pairs used camera projection and which were marked as cuts. These are scalar desktop replays.

## What runs on Hexagon

![An exploded view of three sources of motion. A train passes in front of a city while a heads-up display stays fixed.](docs/figures/layers.svg)

**Which way should a pixel move?** The train can cross the skyline while the heads-up display (HUD) stays still. Neuron+ receives two flat images. It has to infer which motion to follow where the layers meet. The illustration separates them so you can see the problem.

The estimator uses integer patch matching and explicit motion and visibility decisions. Modes 50 and up can [fit a camera turn](docs/algorithm.md#recognizing-a-turn) using floating point math. Mode 53 also checks for [integer scrolling](docs/algorithm.md#scrolling-and-large-turns). Mode 54 extends the search for fast turns. Mode 55 adds a local motion hint for scrolling scenes with parallax or compression. Mode 56 lets a small moving object challenge both background votes when they miss it. Mode 57 checks whether competing motions come from different copies of the same texture. Mode 58 [fits steep turns](docs/algorithm.md#steep-turns-and-narrow-lenses) and uses finer strips where the projection changes quickly. Mode 59 [recovers a falling foreground](examples/README.md#follow-a-falling-object) when both layer votes follow horizontal scenery. Mode 60 [fits diagonal turns](docs/algorithm.md#diagonal-turns-and-overlays) and protects stationary overlays.

Mode 61 [separates exact scrolling from display timing](docs/algorithm.md#scrolling-and-large-turns). A change in the requested output times can no longer exclude an integer shift from the search. It also [tracks larger diagonal turns](docs/algorithm.md#large-diagonal-turns), including turns behind a fixed reticle.

Mode 62 [estimates camera roll](docs/algorithm.md#camera-roll-and-layer-boundaries), protects fixed overlays during fast turns and checks the motion on both sides of a tile border. [Try the turn and roll example](examples/README.md#turn-diagonally-past-a-meter).

Modes 56 through 62 are opt-in experiments with desktop and simulator checks only. Use matching client and worker builds. No trained weights are required. ReallyZero is the GPU reference for comparisons. The current code is an experimental backend and test harness for collaborators.

| Supported in this snapshot | Details |
| --- | --- |
| Output cadence | ×2, ×3 and ×4, producing one, two or three intermediate images per source pair |
| Image sizes | 1280×720 and 1920×1080, with a separate worker build for each |
| Android boundary | A borrowed Vulkan device, a separate FastRPC owner and linear RGBA8 output buffers |
| Hardware evidence | AYN Thor with DD-Turnip 1.2.0, 1.4.2 and 1.5.0. Other device and driver combinations need qualification. |

## Try it on a desktop

**[Compare modes 43 and 46 on real gameplay](examples/gameplay.md#compare-modes-43-and-46)** or bring your own clip. The offline player lets you step through ×2, ×3 and ×4 output, drag a divider across synchronized views and inspect lossless close-ups of the largest local gains and regressions.

### Inspect a single pair

The example generates a moving skyline behind a stationary overlay. It gives the estimator just the two endpoints, then compares its predictions against the withheld intermediate images. Run from the repository root on Linux or WSL with a C++17 compiler. The example needs no Android device or SDK.

```sh
mkdir -p build
g++ -std=c++17 -O2 examples/pair.cpp -o build/pair
build/pair 38 4 build/filtered
build/pair 40 4 build/strokes
```

Open `build/filtered/index.html` and `build/strokes/index.html`. Compare phase 2/4 at the center of the ring and along the ticks below it. Use a fresh output directory for every run. The [example guide](examples/README.md) also explains how to use your own frame pair.

**Why inspect individual tiles?** The mean absolute RGB error across the full midpoint barely changes, from 0.955 to 0.948 on a 0–255 scale. In one 32×32 tile the difference is easy to spot.

![The fixed crosshair is on the right. Mode 38 leaves a cross of errors to the left. Mode 40 cuts the tile’s large errors from 120 pixels to 18.](docs/figures/pixels.svg)

The left panel shows the known midpoint. The other two overlay large misses on that same reference. The error cross sits **24 pixels left** of the real stroke, exactly how far the skyline has moved by this point. Mode 40 suppresses most of the ghost. The thin mark at the top still appears in both maps.

[Inspect all 110 tiles and reproduce the counts](examples/README.md#reading-the-error-map) · [See how the estimator treats stationary strokes](docs/algorithm.md#mode-guide)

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

**Documentation artwork.** Edit the [SVG figures](docs/figures/) and [tile chart](docs/skyline.svg) directly. Keep image-generator output and rendered previews out of the repository. For measurements, include the inputs and settings so another contributor can check the figure.

SDKs, drivers, binaries and recordings are external. See [upstream credit and licensing](NOTICE.md).
