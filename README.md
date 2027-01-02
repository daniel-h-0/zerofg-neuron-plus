# ZeroFG Neuron+

Neuron+ is a frame generator for the NPU of Qualcomm phones (Hexagon, its HVX vector units). It takes two finished pictures of a game, works out what moved between
them, and draws one to three pictures in between. The GPU, which the game needs, only hands over the pictures and shows them. It uses explicit rules, not a trained network.

**[Get Zero 13 for Android](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-13)** · [How it works](docs/algorithm.md) · [Results](RESULTS.md) · [Build](BUILD.md) · [Gameplay demos](examples/gameplay.md)

**ZeroSR research** · [Merlin](integration/droiddeck-dev/zerosr/measurements/MERLIN.md)
retains the sharp 1.5× detail gains and distinguishes three lost exposures
from acceleration on 40 of 48 paired arrivals, up from Kestrel’s 29.
Two-step starts, 738p contrast and mobile cost remain open.
[Build and verify the native trial](integration/droiddeck-dev/BUILDING.md#coast-native-check).
The released Android build and route defaults are unchanged.
What the variants cost on a phone is in [Cost on the Thor](integration/droiddeck-dev/zerosr/measurements/HARDWARE_PARETO_20270101.md).

## State on 2 January 2027

- **Chips.** Neuron+ builds for four Hexagon versions. `v73` (Snapdragon 8 Gen 2) runs on real hardware. `v75`, `v79` and `v81` have only been compiled and simulated.
- **GPU drivers.** The worker's pictures reach Vulkan as DMA-BUF on Turnip and as Android buffers on Qualcomm's own driver. The choice is [automatic](bench/resident/present/link/APP.md#importing-the-planes), and both ran in Skyrim at 30 → 120.
- **Android.** The worker's owner process [finds FastRPC by itself](BUILD.md#how-the-owner-finds-fastrpc), also from an app's own folder.
- **Mode 70 of the standalone engine** now also protects small text and fixed HUDs, as ZeroFG 1.4 does. That [costs time](RESULTS.md#the-hud-memory-and-its-cost): at 1080p use 30 or 40 fps input, not 60. The DroidDeck build still has the [earlier mode 70](integration/droiddeck-dev/README.md#applying-the-engine-patch).
- **Mode 71 is gone** from the source. [Its results](docs/progress/scroll/README.md) remain.
- **ZeroFG 1.4** contains our pull requests [#19](https://github.com/ZeroFGLabs/ZeroFG/pull/19), [#20](https://github.com/ZeroFGLabs/ZeroFG/pull/20) and [#21](https://github.com/ZeroFGLabs/ZeroFG/pull/21).

None of this is in a release yet. Zero 13 is older.

## How it relates to ZeroFG and ZeroSR

| Project | What it does | Relation |
|---|---|---|
| **Neuron+** (here) | Makes frames **between** real ones, on the NPU | |
| [ZeroFG](https://github.com/ZeroFGLabs/ZeroFG) | Makes frames between real ones, on the GPU. Its engine is called ReallyZero | Neuron+ grew out of experiments that moved ZeroFG's motion search to the NPU. It is now an engine of its own: it finds the motion *and* draws the pictures. The standalone version pairs with the [portable presenter](https://github.com/ZeroFGLabs/ZeroFG/tree/v1.4.0/host/portable) of ZeroFG 1.4, which captures, synchronizes and shows. It needs no patch |
| [ZeroSR](https://github.com/daniel-h-0/ZeroSR) | Makes each **real** frame larger and steadier | Runs before Neuron+. They share the NPU, not their motion. The reference networks are in ZeroSR. The continuous models ship with their trainers here. **The part that runs on a device is in this one**, in [`integration/droiddeck-dev/zerosr`](integration/droiddeck-dev/zerosr/README.md) |

![Diagram. The game, the GPU and the NPU are three lanes. The jitter layer in the game shifts each frame. On the GPU the compositor upscales it with a network from the NPU, accumulates frames and sharpens the result. Neuron+ on the NPU makes the frames between two results.](integration/droiddeck-dev/zerosr/figures/overview.svg)

## Development builds

For the current source, start with the [Android build guide](integration/droiddeck-dev/BUILDING.md).
The Zero 13 downloads above are an earlier release.

* **Upscaling** — [Choose the GPU or NPU profile](integration/droiddeck-dev/zerosr/spatial/README.md)
  for arbitrary render sizes. Compare [one-pixel size changes](integration/droiddeck-dev/zerosr/measurements/RATIOS.md)
  and [grid patterns and grain](integration/droiddeck-dev/zerosr/measurements/SURFACES.md) against Zero Lab 13.
  [Training](integration/droiddeck-dev/zerosr/spatial/TRAINING.md) and
  [offline checks](integration/droiddeck-dev/zerosr/tests/README.md#quality-and-replay) use the runtime weights.
* **Frame generation** — Follow the [Neuron+ foreground experiments](bench/resident/adaptive/foreground_study/README.md)
  and [GPU motion studies](integration/droiddeck-dev/zerosr/cost_bench/stencil/README.md).
  The foreground trial is opt-in. The studies include rejected experiments.

## Two ways to use it

**DroidDeck Zero, for playing.** [Zero 13](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-13) is a test pre-release for DroidDeck `cc7a51d` with ZeroSR and Neuron+ in it:

- `DroidDeck-Zero-13-arm64.apk` needs no root and installs beside DroidDeck with its own data. [Installation and checks](integration/droiddeck-dev/zerosr/app/phone/README.md)
- `Zero-Lab-02-cc7a51d.zip` is an overlay for a rooted device and keeps your library, sign-in and settings. [Installer](integration/droiddeck-dev/zerosr/app/lab/README.md)

More: [release guide and known issues](integration/droiddeck-dev/README.md), [what each stage costs](integration/droiddeck-dev/zerosr/measurements/COST.md), [Skyrim comparisons](integration/droiddeck-dev/zerosr/measurements/SKYRIM.md), [earlier answers to testers](integration/droiddeck-dev/LAB-ANSWERS.md#reply-to-sections-8-through-11).

**The standalone engine, for other hosts.** [RC1](distribution/README.md) has a [Windows command line](distribution/windows.md) that turns a recorded sequence into ×2, ×3 or ×4,
and an [Android kit](distribution/android.md) with a C client for Turnip and Qualcomm's own driver, the owner process, and matching Hexagon workers for `v73`, `v75`, `v79` or `v81`. They are test kits. Only `v73` has run on a device. The others still need [integration testing](distribution/android.md#acceptance).

## What is in this repository

| Folder | What it is |
|---|---|
| [`bench/resident/`](bench/resident) | **The engine.** The name is left from its first benchmarks. [`worker.cpp`](bench/resident/worker.cpp) runs on the NPU, [`adaptive/`](bench/resident/adaptive) holds the rules for motion and drawing, [`present/link/`](bench/resident/present/link/INLINE.md) the client that a host links |
| [`rpc/`](rpc) | The thread pool and power settings on the NPU |
| [`examples/`](examples/README.md) | Programs for a PC: one pair, whole clips, scores, a player |
| [`distribution/`](distribution/README.md) | Builds the standalone packages |
| [`integration/`](integration/README.md) | **ZeroSR and Neuron+ in DroidDeck.** The current source |
| [`docs/`](docs/README.md) | Guides, and dated records of every mode |
| [`third_party/`](third_party) | ZeroFG files the build needs, under their own licence |

## Which mode

A mode is a set of rules for finding motion and drawing with it. The numbers count experiments: most modes contain the ones before them, but a higher number is not always better. These are the ones worth choosing. [Older modes](docs/progress/README.md#modes-that-later-ones-contain) are in the records. Use a client and workers from the same build. ReallyZero is ZeroFG's GPU engine, used here as the reference.

| Mode | Role | Use when | Key evidence / tradeoff |
|---|---|---|---|
| **70** | Default | General gameplay at ×2, ×3 and ×4, above all with HUDs, minimaps, thin letters or a weapon in view | Draws near objects apart from a turning background and corrects the midpoint at ×2. The standalone engine also keeps fixed screen details in place with its [HUD memory](RESULTS.md#the-hud-memory-and-its-cost). On the Thor a fast 1080p pair at ×2 takes 14.5 ms with it, and 12 % are late at 60 → 120. Without it, a pair took 12.9 ms and at most 1 of 192 was late. At 720p, and at 1080p with 30 or 40 fps input, none were late. |
| **69** | Lightweight / baseline reference | General footage, uneven/repeating cadences, or baseline comparison without Mode 70 foreground/HUD stages | Matches 68 byte for byte without timestamps (374/374 desktop comparisons). With timestamps, improved 48/374 OpenMW frames (326 unchanged); camera shake regressed 38 frames. |
| **46** | Latest overlay-protected mode with Thor contention data | Reproducing measured on-device GPU headroom with HUD protection | +12.7% to +46.4% throughput for a competing 720p ReallyZero job on the AYN Thor, against ReallyZero in the foreground, across [six settings](RESULTS.md#gpu-contention) (720p and 1080p, ×2 to ×4; 3.54 ms higher real-frame age at 720p ×4 only); 0 regressions on overlay controls. |
| **38** | General-quality baseline with Thor pair timings | Lightweight quality/timing comparisons | 2.613 vs ReallyZero 2.615 MAE across 135 recorded clips (2,700 withheld frames); 3.44–12.84 ms warm pair on Thor. |
| **37** | `consumer.cpp` client default | Reproducing the standalone presenter baseline | +12.9% to +43.7% competing GPU throughput vs ReallyZero on Thor. |

### What it accepts

| Configuration | Details |
| --- | --- |
| Output cadence | ×2, ×3, and ×4 (one, two, or three intermediate images per source pair) |
| Image sizes | 1280×720 and 1920×1080 (one compiled worker per height) |
| Shared motion (ZeroSR) | 720p only, experimental; modes 64–70 share the 7,392-byte record. See [Thor producer measurements](integration/droiddeck-dev/LAB-ANSWERS.md#the-shared-motion-record-on-the-npu) and the [mode 70 replay with ZeroSR](integration/droiddeck-dev/BUILDING.md#shared-motion-bench). |
| Android boundary | The app's own Vulkan device, a separate owner process for the NPU, and linear RGBA8 pictures, imported as DMA-BUF or as Android buffers |
| Hexagon targets | `v73` (8 Gen 2): tested on the AYN Thor. `v75` (8 Gen 3), `v79` (8 Elite) and `v81` (8 Elite Gen 5): compiler and simulator only |
| GPU drivers tested | On the Thor (Adreno 740): DD-Turnip 1.2.0 to 2.0.0, and Qualcomm's own driver in the [plane import check](docs/validation.md#plane-import-on-a-device) and in [Skyrim at 30 ×2 and 30 ×4](integration/droiddeck-dev/zerosr/measurements/NEURON_PLANES.md#in-a-live-game). Other devices and drivers need their own test. |

## Evidence

- **Current costs:** [January 2027 on the Thor](RESULTS.md#january-2027-on-the-thor), with the [full comparison](integration/droiddeck-dev/zerosr/measurements/HARDWARE_PARETO_20270101.md).
- **Mode 70 at ×2:** [Interactive viewer](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/mode-70-substep/Neuron-Substep-70.html) · [OpenMW & F1 scores](docs/progress/substep/README.md) · [Algorithm](docs/algorithm.md#mode-70-midpoint-sampling) · [F1 cadence report](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/reference-v1/Neuron-F1.html) ([details](docs/progress/reference/README.md)).
- **Mode 69 camera acceleration:** [Interactive viewer](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/mode-69-clock/Neuron-Clock-69.html) · [OpenMW results](docs/progress/clock/README.md) · [Source timestamps](bench/resident/present/link/INLINE.md#optional-source-timestamps).

Orbit, frames 12 → 16, midpoint frame 14 (mean absolute RGB error out of 255, lower is better):

Mode 68 · 23.9884 | Mode 69 · 11.2477 | Withheld frame
:---:|:---:|:---:
<img src="docs/progress/clock/orbit-4-gain-68.png" width="300" alt="Orbit frame 14, mode 68"> | <img src="docs/progress/clock/orbit-4-gain-69.png" width="300" alt="Orbit frame 14, mode 69"> | <img src="docs/progress/clock/orbit-4-gain-ref.png" width="300" alt="Orbit frame 14, reference">

## Try it on a PC

The [gameplay player](examples/gameplay.md) compares modes side by side at ×2, ×3, and ×4 with split views and crops. For a dependency-free single-pair check (Linux/WSL, C++17):

```sh
mkdir -p build
g++ -std=c++17 -O2 examples/pair.cpp -o build/pair
build/pair 38 4 build/filtered
build/pair 40 4 build/strokes
```

Open `build/filtered/index.html` and `build/strokes/index.html` (use a fresh output directory per run). See the [example guide](examples/README.md) for using your own frame pair.

## How one pair becomes pictures

1. **Vulkan** waits for the real inputs (captures A and B on a new sequence, then only C when reusing B).
2. **Hexagon** estimates motion per pair and writes intermediate images (`¼, ½, ¾` at ×4) into shared linear RGBA8 buffers.
3. **The presenter** polls completion, acquires images for sampling, and releases each slot after its last reader retires. ZeroFG 1.4 does this by itself. A 1.3.0 checkout needs [`host-poll.patch`](BUILD.md#presenter).

## Working on it

| Task | Reference | Check |
| --- | --- | --- |
| Improve motion, occlusion, or HUD stability | [Algorithm](docs/algorithm.md) and [mode guide](docs/algorithm.md#mode-guide) | `bash examples/check.sh` and `bash check.sh` |
| Integrate client with host | [Build](BUILD.md#android-client) and [callback lifecycle](bench/resident/present/link/APP.md) | Verify polling, reader retirement, and clean shutdown |
| Optimize DSP memory use | [1080p memory schedule](docs/algorithm.md#1080p-memory-schedule) and [bands.h](bench/resident/adaptive/bands.h) | Compare whole-frame and windowed output at both heights |
| Measure offload or debug a failed run | [Validation and diagnostics](docs/validation.md) | Report driver, timing window, delivered images, and failures |

Edit the [SVG figures](docs/figures/) and [tile chart](docs/skyline.svg) directly; keep generated previews out of Git.

The project's own source is under [Apache-2.0 OR GPL-2.0-or-later](LICENSE.md). Weights, pictures, and release downloads are outside that license. SDKs, drivers, binaries, and recordings are external. See [NOTICE.md](NOTICE.md).
