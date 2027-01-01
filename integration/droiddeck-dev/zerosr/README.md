# ZeroSR in DroidDeck

ZeroSR turns a small, aliased game picture into a large, steady one: every real frame, usually 1280 × 720, becomes one picture for the screen, usually 1920 × 1080.
This folder is its whole working version for Android: the part that runs in the game, the part in DroidDeck's compositor, the NPU
workers, the app that controls them, and the tests and measurements behind them. It also holds the
adapter that hands ZeroSR's finished pictures to Neuron+, the frame generator.

![Diagram. The game, the GPU and the NPU are three lanes. The jitter layer in the game shifts each frame. On the GPU the compositor upscales it with a network from the NPU, accumulates frames and sharpens the result. Neuron+ on the NPU makes the frames between two results.](figures/overview.svg)

[Choose an upscaling profile](spatial/README.md) · [Train the continuous models](spatial/TRAINING.md) · [Run quality checks](tests/README.md#quality-and-replay)

[Kestrel](measurements/KESTREL.md) recovers more target-aligned
detail than Balanced in both sharp 1.5× directions. Check the
reverse 702p result, the cases that still regress and the cost of
the shared motion pass. This is an [optional native trial](../BUILDING.md#coast-native-check).
The released GPU and NPU settings are unchanged.

[Lark](measurements/LARK.md) recovers more sharp detail in both
directions at 1.5×. Compare [Wren](measurements/WREN.md), Smooth and
Lark on fine detail, grain, grid patterns and 2,804 loss and speed clips.
Inspect the recovery exceptions before choosing a trial.
[Build the native trials](../BUILDING.md#coast-native-check).

[Finch](measurements/FINCH.md) trains a display correction on moving
edges. Compare it with Cove on two directions, neighboring sizes,
repeated losses and matched accelerations. Includes the fitting code.
[Build the native trial](../BUILDING.md#coast-native-check).

[Cove](measurements/COVE.md) improves the primary sharp pan
in both directions and corrects the reverse motion regressions.
See the tradeoffs on neighboring sizes and Channel 55.
[Compare Reef and Cove](../BUILDING.md#coast-native-check).

[Reef](measurements/REEF.md) improves the primary sharp pan in
both directions and clears Cross 43 and Rotate 43. Compare the
two neighboring sizes and the reverse cycle error on sheet 2.
[Build the Wake, Brake and Reef trials](../BUILDING.md#coast-native-check).

[Wake](measurements/WAKE.md) improves detail at 1.5× in both directions.
Check the 1312 × 738 regression, first-arrival decisions and mixed
recovery on the matched acceleration clips before promotion.
[Build both trials](../BUILDING.md#coast-native-check).

[Surf](measurements/SURF.md) reduces the remaining gap to Balanced
on the fast 1.5× pan. Compare Surf and Swell with the same workers,
then inspect the rapid skips and acceleration controls separately.
[Build both trials](../BUILDING.md#coast-native-check).

[Swell](measurements/SWELL.md) improves on Tide in both directions
of the fast 1.5× pan. Compare both native trials with a shared set of
worker binaries. Rapid skips and acceleration remain open checks.
[Rebuild and compare](../BUILDING.md#coast-native-check).

[Tide](measurements/TIDE.md) recovers some of Balanced’s sharp detail
on the fast 1.5× diagonal in both directions and keeps Coast Recovery’s
queued and mixed releases. See the steeper diagonal exception and
the two rapid sets with no change. [Check the native build](../BUILDING.md#coast-native-check).

[Flint](measurements/FLINT.md) gains sharp detail and stability on
the original six 1.5× pans. The phase shader drops to 24 registers
in a static compile. Compare both release rules on 64 new clips.

[Beam](measurements/BEAM.md) halves display register use in a static
compile and improves sharp contrast, image error and motion stability
on the large 1.5× pans. The replay includes 96 additional recovery clips.

[Arc](measurements/ARC.md) improves moving detail and averaged-input
stability on the 1.5× pan suite. Its separate phase control reduces
false jumps during acceleration. Mobile cost and recovery after repeated
skips remain open.

[Prism replay results](measurements/PRISM.md) compare moving detail at
1.5× with [Lift](measurements/LIFT.md) and isolate the effect of missing
a picture during a pan. The Android profiles remain unchanged.

## The four stages

| Stage | What it does | Runs on | Code | Read |
|---|---|---|---|---|
| **1. Jitter** | Shifts what the game draws by a part of a pixel, a different way each frame, and writes down which way | the game's process | [`layer/`](layer/jitter_trial_layer.c) | [Why the picture is jittered](TEMPORAL.md#why-the-picture-is-jittered) |
| **2. Spatial** | Upscales the frame; a small network corrects the brightness of each output pixel | GPU, the network on GPU or NPU | [`compositor/`](compositor/jitter_sr_hook.h), [`npu_sr/`](npu_sr/zsr_npud.cpp) | [Continuous Grid](https://github.com/daniel-h-0/ZeroSR/blob/main/networks/CONTINUOUS.md), [timings](measurements/HTP.md) |
| **3. Temporal** | Follows what moves and adds the frame's samples to those of earlier frames (the *accumulator*). Where it is not sure, it shows the spatial picture | GPU | [`compositor/jsr_acc.h`](compositor/jsr_acc.h), `jsr_acc*.frag` | **[How ZeroSR adds up frames](TEMPORAL.md)** |
| **4. Sharpening** | Sharpens the picture shown, never the one that is kept | GPU | [`compositor/jsr_acc.frag`](compositor/jsr_acc.frag) | [Settings](SETTINGS.md#compositor-settings) |

Neuron+ comes after ZeroSR and is a separate engine. It takes two finished pictures and makes the ones between them on the NPU. The adapter is
[`compositor/framegen_neuron.cpp`](compositor/framegen_neuron.cpp). The engine itself is not in this folder: the build [puts it together](https://github.com/daniel-h-0/zerofg-neuron-plus/blob/main/integration/README.md#where-the-code-comes-from) from the Neuron+ repository. It does not use ZeroSR's motion.
ReallyZero, the GPU engine of ZeroFG, can take its place.

Each part can fail without stopping the next:

- The network's correction is late: the frame is upscaled without it.
- The jitter is not in the picture, or its label is wrong: there is no history, and the spatial picture is shown.
- Neuron+ misses its time: that generated frame is left out. The GPU never fills in for it.

## Folders

| Folder | What is in it |
|---|---|
| [`layer/`](layer) | The Vulkan layer in the game: jitter, frame cap, the phase ledger |
| [`compositor/`](compositor) | What goes into DroidDeck's `libdroiddeckwayland.so`, apart from a few headers it shares with the layer, the worker and the app: the hook, the shaders with their compiled headers, the Neuron+ adapter, and the patch for each DroidDeck version |
| [`npu_sr/`](npu_sr) | The NPU worker for the spatial network, and its protocol |
| [`neuron_fg/`](neuron_fg) | Starts Neuron+'s workers in the older setup for a rooted device. The app [starts them itself](app/zero_child.h) |
| [`app/`](app/README.md) | The Zero Lab controls, and the two packages: [separate app](app/phone/README.md) (no root) and [overlay](app/lab/README.md) (root) |
| [`suite/`](suite/README.md) | Programs that build, package and check the parts together, and the older standalone setup for a rooted device |
| [`tests/`](tests/README.md) | Checks of single parts: layer, workers, shaders |
| [`spatial/`](spatial/README.md) | Continuous GPU and NPU models, training, export and comparison with earlier networks |
| [`temporal_bench/`](temporal_bench/README.md) | Rendered scenes with a known true picture, to judge the accumulator |
| [`cost_bench/`](cost_bench/README.md) | What each stage costs on the Thor, without a game |
| [`measurements/`](measurements/README.md) | Dated results from the Thor and what they decided |
| [`early/`](early/README.md) | The first experiments, kept for their results |

## Where to start

| You want to | Go to |
|---|---|
| Play with it | [Android guide](app/README.md), then the [gameplay checklist](app/TESTING.md) |
| Understand it | [How ZeroSR adds up frames](TEMPORAL.md), with a [glossary](TEMPORAL.md#glossary) |
| Look up a setting or a state file | [Settings and state files](SETTINGS.md) |
| Find out why it isn't sharper than the spatial picture | [Why the temporal part is not running](SETTINGS.md#why-the-temporal-part-is-not-running) |
| Change the accumulator | [Temporal bench](temporal_bench/README.md) |
| See what a stage costs | [What each stage costs](measurements/COST.md) |
| Change the layer, a worker or a shader | [Tests](tests/README.md) |
| Build it | [App and overlay](app/README.md#private-build-inputs), [compositor](suite/README.md#review-files-and-build) |
| Find missed frames | [NPU scheduling](measurements/SCHEDULING.md), [pacing](measurements/PACING.md), [queue depth](measurements/QUEUE.md) |

## Sizes

In a development build, start with **ZeroSR GPU** (`grid=any`) for dynamic
resolution or **ZeroSR NPU** (`grid=npu` with `npu_knots=1`) for a steady
render size. GPU uses the current frame. NPU buffers one source frame.
Both profiles start with full correction strength, 0% sharpening, jitter off
and frame generation off. See [how the profiles scale](spatial/README.md)
and [how they compare with Lab 13](measurements/RATIOS.md).

### Earlier Grid and specialist modes

ZeroSR takes the real input and output sizes. 75 % can mean 1440 × 810 to 1920 × 1080 or 1536 × 864 to 2048 × 1152; nothing is resized
through a fixed 540p or 720p picture. Which network runs depends on where and for what size:

| Where | Size | Network |
|---|---|---|
| GPU (`grid=lite`, `grid=full`) | Exactly 1.5 × or 2 × | Grid Lite or Grid Full, with the last layer trained for that ratio |
| | Any other | The same, with a last layer [computed for the sizes in use](https://github.com/daniel-h-0/ZeroSR/blob/main/networks/CONTINUOUS.md) |
| NPU (`grid=npu`) | 720p or 540p to 1080p | The stock network, ZeroSR15 or ZeroSR20. It returns the finished correction |
| | Any other | Grid Lite. It returns eight features a pixel, and the GPU does the last layer ([timings at 11 sizes](measurements/HTP.md#continuous-grid-lite-on-thor)) |

To check the weights, the projection and the picture against a ZeroSR checkout:

```sh
python3 suite/host_chain.py PATCHED_DROIDDECK --continuous --direct-r8 --zerosr ZEROSR_CHECKOUT
```

## Releases

| Release | DroidDeck | Temporal stage |
|---|---|---|
| [Zero 13](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-13), the latest | `cc7a51d` | Accumulator, as described here. The Lab [stays in effect](app/lab/README.md#recovery) when Android compiles DroidDeck while idle, and DroidDeck's setup work every five minutes waits for the game to end |
| [Zero 12](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-12) | `2943af0` | The same image and speed. DroidDeck lists the library again on the cores games leave free |
| [Zero 11](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-11) | `2943af0` | The same image and speed. DroidDeck's own background work takes less of the game's cores, but a repeated library search takes 6 to 8.5 minutes |
| [Zero 10](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-10) | `2943af0` | The same image and speed. The Lab no longer turns itself off |
| [Zero 09](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-09) | `2943af0` | The same. Neuron+ costs [half as much in fast turns](measurements/COST.md#fast-camera-turns) |
| [Zero 08](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-08) | `2943af0` | The same |
| [Zero 07](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-07) | `0525a46` | The same |
| [Zero 06](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-06) | `0525a46` | The same accumulator, before the jitter [reached more games](measurements/JITTER_REACH.md) |
| [Zero 05](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-05) | `0525a46` | Accumulator, first version: less detail in motion |
| [Zero 04](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-04) | `8283f43` | Four-phase resolve, then a TSR pass |

All are test pre-releases. The four-phase resolve is still in the code (`tsr=0`), the TSR pass is not.

## Names that differ from what they name

The first experiment was called *jitter trial*. The folder has a better name now, but what is installed on devices keeps the old one, so that updates and
rollbacks still find it:

| Name | What it is |
|---|---|
| `VK_LAYER_THOR_jitter_trial`, `libVkLayer_thor_jitter_trial.so`, `jitter_trial_layer.c` | The game layer |
| `files/jitter-trial/`, `jitter-trial.conf` | The folder with the settings and state files in the data of the DroidDeck Zero app, and the layer's settings in it. With the Zero Lab overlay the folder is `files/zero-lab-02/` |
| `JITTER_TRIAL_*` | The layer's environment variables |
| `jitter_sr_*`, `jsr_*` | ZeroSR in the compositor. `jsr_acc*` is the accumulator |
| `zsr_*` | The spatial network's NPU worker and protocol |
| `zfn_*`, `neuron_*` | Neuron+ in DroidDeck |
| `zero_*`, `Zero*.kt` | The app and what it shares with the compositor |
