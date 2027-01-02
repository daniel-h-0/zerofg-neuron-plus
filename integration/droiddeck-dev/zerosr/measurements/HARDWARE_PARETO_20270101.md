# Cost on the Thor, 1 and 2 January 2027

What ZeroSR, Neuron+ and ZeroFG cost on the AYN Thor (Snapdragon 8 Gen 2: Adreno 740 GPU, Hexagon v73 NPU), alone, together and
in live games. The page compares the candidates of that week and says which ones are worth their time. No run added a GPU fault.

The JSON files are summaries of the runs. Build hashes, user IDs and repository names were removed from them. Their figures are unchanged.

## In short

- **Neuron+:** `cove_anchor` is the best of eight workers. It adds 0.17 ms to a 1080p ×2 pair. At 60 → 120 it was never late in two of
  three runs, and once in 192 pairs in the third.
- **The persistent HUD memory of the standalone engine is not free.** It repairs HUDs that earlier workers smeared, but at 1080p 60 → 120 it
  missed 59 of 480 deadlines. [Details](#the-persistent-hud-memory).
- **ZeroSR:** `r8_merlin_clock` recovers from a skipped picture at once and costs about 0.2 ms more than plain R8. Full Merlin costs 4.7
  times as much, and one of its steps does not build on Qualcomm's own driver.
- **Together:** a saturated GPU did not slow the NPU, and the NPU hardly slowed the GPU.
- **ZeroFG 1.4:** the pre-release snapshot took 36 to 48 % less GPU time than 1.3 at 1080p.

## Neuron+: eight workers compared

Each worker ran five times forwards and five times backwards through the list, 48,560 calls in all. Every picture, cut decision and counter
matched its reference. *Late* counts pairs that took longer than the time between two real frames. Milliseconds, mean of all calls.
[Figures](evidence/neuron-hvx-shootout-20270101.json).

| Worker | 1080p coast 60 ×2 | Late | 1080p coast 40 ×3 | 1080p coast 30 ×4 | 1080p recorded 30 ×4 | 720p station 30 ×4 |
|---|---:|---:|---:|---:|---:|---:|
| `hoist` (control) | **12.760** | 0/480 | 14.300 | 16.656 | 12.510 | 5.782 |
| `travel_compact` | 12.887 | 0/480 | 14.392 | 16.725 | 13.439 | 6.107 |
| `travel_shared` | 12.873 | 0/480 | 14.387 | 16.736 | 13.405 | 6.062 |
| `curb` | 12.889 | 0/480 | 14.396 | 16.726 | 13.466 | 6.128 |
| `cove` | 12.932 | 0/480 | 14.419 | 16.741 | 13.745 | 6.246 |
| `cove_guarded` | 12.974 | **1/480** | 14.481 | 16.785 | 14.201 | 6.436 |
| **`cove_anchor`** | **12.931** | 0/480 | 14.411 | 16.698 | 13.819 | 6.225 |
| `cove_anchor_ink` | 13.963 | **28/480** | 14.446 | 17.236 | 15.256 | 7.108 |

- The simulator had predicted that Cove would cost 23.6 % more. On the chip the motion search and memory traffic dominate, and the extra arithmetic
  mostly hides behind them. `cove_anchor` cost 1.3 % more than `hoist` at 1080p 60 ×2.
- On recorded 1080p gameplay at ×4 the difference is larger: 1.31 ms.
- `cove_anchor_ink` is late too often at 60 ×2. Its inner loop is plain C++ and would need rewriting for HVX.
- Doing the same repairs afterwards on the CPU took 3.0 to 5.5 ms at 1080p, up to 11.4 ms in the worst case. That does not fit.

### The persistent HUD memory

Mode 70 of the [standalone engine](../../../../bench/resident/adaptive) has one more step than `cove_anchor`: a [memory of fixed screen details](../../../../bench/resident/adaptive/hud_memory.h),
ported from ZeroFG 1.4. A separate run compared the two with four worker threads and ten balanced repetitions.

| | `cove_anchor` | With the HUD memory |
|---|---:|---:|
| 720p coast 60 ×2, mean / longest | 7.81 / 11.39 ms | 8.62 / 12.37 ms |
| Late at 720p | none | 0 of 3,500 |
| Late at 1080p, 30 and 40 fps input | none | 0 of 1,820 |
| 1080p coast 60 ×2, mean / 95 % / longest | 12.94 / 15.65 / 16.09 ms | 14.50 / 17.33 / 18.41 ms |
| **Late at 1080p coast 60 ×2** | **0 of 480** | **59 of 480 (12.3 %)** |

`cove_anchor` was never late in this run, in 5,800 calls, and all 956 pictures matched the PC. About 90 % of the added time is spent updating
the memory, not drawing from it. On average it adds 0.55 ms at 720p and 0.97 to 1.51 ms at 1080p with 30 or 40 fps input.

It is there for its pictures. On a turning 3D scene with a see-through minimap, the signal-to-noise ratio of the HUD rose from 14.79 to 21.94 dB.
An opaque minimap with a repeating pattern went from 11.60 dB to an exact copy (reported as 99 dB). A moving railing with the same pattern was not
mistaken for a HUD.

**Every standalone worker has the HUD memory. There is no switch.** At 1080p, give it 30 or 40 fps input, or measure 60 → 120 in the game first.
The live games below ran `cove_anchor` from the development workspace, without the HUD memory. The [DroidDeck build](../../README.md#applying-the-engine-patch)
of this repository has neither: its engine is pinned to an earlier mode 70.

## Neuron+ beside a busy GPU

The same calls on the NPU, with the GPU idle, with a light load (`r8_merlin_clock`) and with a full one (Merlin in a loop, 97.1 % busy at 692 MHz).
5,520 calls, no mismatch. Means in milliseconds. [Figures](evidence/gpu-npu-contention-20270101.json).

| 1080p | GPU idle | Light load | Full load |
|---|---:|---:|---:|
| Coast 60 ×2, `hoist` | 12.851 | 12.797 | 12.673 |
| Coast 60 ×2, `cove_anchor` | 13.020 | 12.970 | 12.831 |
| Coast 40 ×3, `cove_anchor` | 14.489 | 14.384 | 14.291 |
| Coast 30 ×4, `cove_anchor` | 16.806 | 16.743 | 16.621 |
| Recorded 30 ×4, `cove_anchor` | 11.263 | 11.163 | 11.059 |

- **The NPU ran 0.14 to 0.20 ms faster beside a full GPU.** A likely reason is that the busy GPU holds the shared memory at a higher clock. That was not
  measured.
- **`cove_anchor` at 60 ×2 was late in 1 of 192 pairs** with the GPU idle (17.25 ms) and again with the light load (17.06 ms), and never at full load.
  `hoist` was never late. At ×3 and ×4 neither was.
- In the other direction, ZeroSR's spatial step took 1.796 ms with and without Neuron+ running. `r8_merlin_clock` took 0.03 to 0.05 ms more, which is
  within the spread: the two halves of the direct comparison ran at different GPU clocks.

## ZeroSR with jitter on the GPU

Replays of three made-up pans, without a game. Medians in milliseconds, with the GPU clock where it matters. The last column is a pan in which three
pictures are lost at frame 20: does the phase search notice in the first frame after the gap? *R8* is the accumulator with its first display step,
and the names below it are described in [Lark](LARK.md), [Kestrel](KESTREL.md) and [Merlin](MERLIN.md).
[Figures](evidence/track-a-adreno740-20270101.json).

| Variant | Turnip, 720p → 1080p | Turnip, 540p → 1080p | Qualcomm's driver, 720p → 1080p | Finds the skip |
|---|---:|---:|---:|---|
| Spatial only | 1.800 (615 MHz) | 1.292 | 4.782 | does not look for it |
| R8 | 3.597 (615 MHz) | 2.826 | 7.572 | two frames late |
| **`r8_merlin_clock`** | **3.828** (615) / **3.439** (692 MHz) | 2.886 | **7.790** | **at once** |
| Lark | 10.053 | 3.974 | fails | at once |
| Kestrel | 14.944 | 5.342 | fails | at once |
| Merlin, phase decision only | 14.980 | 5.354 | fails | at once |
| Merlin, display only | 16.068 | 5.357 | fails | at once |
| Merlin | 16.098 | 5.363 | fails | at once |

- **`r8_merlin_clock` joins Merlin's phase decision to R8's display step.** At equal clocks it costs 0.22 ms more than R8 on Qualcomm's driver and 0.23 to
  0.25 ms more on Turnip. Full Merlin is 4.7 times as expensive. The saving has a price: it leaves out Merlin's detail network. Its pictures have
  not been scored yet, and its source is not part of this export.
- The display step makes Lark, Kestrel and Merlin expensive. It took 1.5 ms in R8, 8.2 in Lark and 14.0 in Merlin.
- On Qualcomm's driver (`0x802a4035`) the pipeline of that step fails to build for Lark, Kestrel and Merlin with `VK_ERROR_UNKNOWN` (−13). ZeroSR then runs
  without it, and the phase search goes wrong. R8 and `r8_merlin_clock` built all 17 passes.
- The first start, with an empty shader cache, took 1.5 to 1.9 s for R8 and 3.3 s for Merlin on both drivers.

Turnip was DD-Turnip 1.9.0 with a local fix.

## ZeroFG 1.3 and 1.4 on the GPU

ReallyZero, ZeroFG's generator, without a game. The newer version is a snapshot from shortly before the release (`256cd6b`). Its shaders differ from
[1.4.0](https://github.com/ZeroFGLabs/ZeroFG/releases/tag/v1.4.0) (`e642f8d`), which has not been timed here. Medians in milliseconds.
[Figures](evidence/zerofg-256cd6b-adreno740-20270102.json).

| | Turnip, 1.3 | Turnip, snapshot | Qualcomm, 1.3 | Qualcomm, snapshot |
|---|---:|---:|---:|---:|
| 720p ×2 | 1.709 | **1.394** (−18.4 %) | 2.123 | **1.564** (−26.3 %) |
| 720p ×4 | 3.571 | **2.001** (−44.0 %) | 4.377 | **2.717** (−37.9 %) |
| 1080p ×2 | 2.575 | **1.654** (−35.8 %) | 3.487 | **2.242** (−35.7 %) |
| 1080p ×3 | 4.428 | **2.526** (−43.0 %) | 5.447 | **3.222** (−40.8 %) |
| 1080p ×4 | 6.319 | **3.319** (−47.5 %) | 7.666 | **4.308** (−43.8 %) |

The snapshot drew the pictures of ×3 and ×4 in one batch. Its compatibility path gave the same bytes as the automatic one.

## Live games, 2 January

A prototype build for DroidDeck 0.9.2 (`922b6a9`) with `cove_anchor`, `r8_merlin_clock` and both plane imports. *Lock* is the share of frames that
used their history. [Figures](evidence/live-922-verification-20270102.json).

Skyrim SE outdoors, 1280×720 → 1920×1080:

| Driver for the display | Setting | Pictures per second | Lock | GPU | NPU, mean |
|---|---|---:|---:|---:|---:|
| Turnip | 40 ×3, spatial only | 40 → 120 | – | 86 % at 692 MHz | 8.58 ms |
| Turnip | 40 ×3, `r8_merlin_clock` | 40 → 120 | 100 % | 95 % at 692 MHz | 5.14 ms |
| Turnip | 30 ×4, DMA-BUF import | 30 → 120 | 100 % | 78 % at 608 MHz | 5.63 ms |
| Turnip | 30 ×4, Android import | 30 → 120 | 100 % | 78 % at 615 MHz | 5.31 ms |
| Qualcomm | 30 ×2, title screen | 30 → 60 | 100 % | 66 % at 295 MHz | 4.10 ms |
| Qualcomm | 30 ×4, title screen | 30 → 120.1 | 100 % | 70 % at 295 MHz | 5.09 ms |
| Qualcomm | 30 ×4, outdoors | 30 → 119.0 | 100 % | 87 % at 692 MHz | 5.75 ms |

- The rates are pictures the compositor gave to Android, not pictures seen on the panel.
- **The NPU needed 40 % less time with the jitter at 40 ×3.** That is one run of each setting. Steadier edges probably make the motion search easier, but
  this does not prove it.
- On Qualcomm's driver `neuron_import=auto` chose Android buffers by itself. See [Neuron+ planes](NEURON_PLANES.md#in-a-live-game). 40 ×3 was not run there.
- An unpatched Turnip 2.0.0 in the game hung the GPU while Qualcomm's driver drew the display. Frame generation was still off. The runs above used a
  patched copy.
- **Ion Fury was not jittered at all before.** It draws through OpenGL (Zink), and Zink now uses `VK_EXT_multi_draw`, which the layer did not know. With
  [both calls added](../layer/jitter_trial_layer.c) all 57,128 draws of a five-second window were moved, and Neuron+ ×3 ran 40 → 120 with 4.69 ms on the NPU.

### The NPU networks of ZeroSR

Short self-checks inside the app, mean times of the network alone:

| Check | Mean |
|---|---:|
| The stock network `ZeroSR15`, 720p → 1080p | 0.99 to 1.09 ms (three sessions) |
| ZeroSR NPU, 1365×767 → 1920×1080 | 2.23 ms |
| ZeroSR NPU features, 1440×810 → 1920×1080 | 2.01 ms |
| Paired with Neuron+ | 1.30 ms, and about 5.10 ms for Neuron+ |

All eight of the app's checks passed as an ordinary app user.

### What the jitter layer costs

The layer with its pattern on and off, same scene, 1 January, DroidDeck 0.9.2 with DD-Turnip 2.0.0.
[Figures](evidence/jitter-reach-live-20270101.json).

| Game | Drawn with | Draws moved | FPS, on and off | GPU |
|---|---|---:|---:|---:|
| SPRAWL | DXVK | 58.4 % | 43.60 and 43.68 | 99.7 % |
| Thymesia | vkd3d (Direct3D 12) | 58.6 % | 33.52 and 33.56 | 99.8 % |
| System Shock | DXVK | 48.8 % | 35.80 and 35.88 | 99.9 % |
| Skyrim SE | DXVK | 69.8 % | 40.00 and 39.98 (capped) | 81.2 % |
| Queen's Domain, title screen | DXVK | 25.4 % | 40.00 and 39.98 (capped) | 81.6 % |

The three games that fill the GPU lost 0.1 to 0.2 % of their frame rate. SPRAWL, Thymesia and System Shock hand over 10-bit SDR pictures
(`A2B10G10R10`). The guard that keeps HDR pictures away from ZeroSR's 8-bit networks also turns those away for now.

## Limits

- One device. `v75`, `v79` and `v81` workers compile and agree with the reference in the simulator. They have not run on a phone.
- The coast and station sequences are test material for the NPU. Times in a game depend on its motion.
- The comparisons of whole runs in live games are single runs unless a table says otherwise.
