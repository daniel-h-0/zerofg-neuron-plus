# Neuron+ planes on Qualcomm's own driver

On 1 January 2027 the worker's planes were imported as Android images on the
Thor's stock Adreno 740 driver, with no GPU or driver allow-list. Every
generated, fitted and real picture was exact. Turnip kept its DMA-BUF path.
How the import works is in [tests/native](../tests/native/README.md#native-android-planes).

## What was compared

The [device test](../tests/native/neuron_device_test.cpp) runs the compositor's
own `framegen_neuron.cpp` with real workers and makes four comparisons, each
of every pixel:

- **in**: an input plane as the NPU's mapping holds it, against the same GPU
  commands on an ordinary image;
- **out**: the picture shown from a generated plane, against the same commands
  on an ordinary image filled from that mapping;
- **real**: the real picture handed back, against the source;
- **npu**: the worker's answers, against a second worker fed only by the CPU.

Six frames of a textured pan at ×4 give 15 generated pictures for each case.

| Game size | Plane | Path | Stock, Android import | Turnip, DMA-BUF | Turnip, Android import |
|---|---|---|---|---|---|
| 1280×720 | 720p | copy | exact | exact | exact |
| 1280×720 | 720p | direct blit | exact | exact | exact |
| 1920×1080 | 1080p | copy | exact | exact | exact |
| 1920×1080 | 1080p | direct blit | exact | exact | exact |
| 1440×810 | 1080p | scale, direct | exact | exact | exact |
| 1440×810 | 1080p | scale, staged | exact | exact | exact |
| 1440×810 | 1080p | pad, direct | exact | exact | exact |
| 1280×640 | 720p | pad, staged | exact | exact | exact |
| 854×480 | 720p | scale, direct | exact | exact | exact |

[ZeroFG's portable kit](../../../../bench/resident/present/link/APP.md#importing-the-planes)
was exact at 720p and 1080p with RGBA8 and A2B10G10R10 sources, in mode 38 on
both drivers and in mode 70 on the stock driver. `neuron_import=dmabuf` on the
stock driver was refused before any worker started. The kit's equivalent
threw while opening, with both reasons.

## Time

Milliseconds. The screens were at Home and the GPU ran at whatever clock it chose
for a few short jobs, so these compare paths. They are not game costs.

| | Stock, Android import | Turnip, DMA-BUF | Turnip, Android import |
|---|---:|---:|---:|
| GPU, both input copies, 720p | 0.198 | 0.182 | 0.185 |
| GPU, three output copies, 720p | 0.387 | 0.387 | 0.380 |
| GPU, both input copies, 1080p | 0.465 | 0.444 | 0.464 |
| GPU, three output copies, 1080p | 0.847 | 0.826 | 0.854 |
| NPU call, three pictures, 720p | 4.06 | 4.06 | 4.06 |
| NPU call, three pictures, 1080p | 8.25 | 8.24 | 8.23 |
| Session open, 720p | 170 | 151 | 159 |
| Session open, 1080p | 197 | 186 | 199 |

GPU figures are means of six inputs or five outputs, NPU figures medians of
five. The Android import adds the layout check at each session open. Repeated
alone it took 4 to 10 ms. Cold at 1080p it took 14 to 16 ms. [Without a worker](../tests/native/neuron_ahb_copy.cpp),
a 1080p copy into a plane took 0.355 ms on the stock driver against 0.333 ms
between two ordinary images (medians of 40).

## In a live game

On 2 January 2027 both imports ran in Skyrim SE inside DroidDeck 0.9.2 (`922b6a9`),
1280×720 → 1920×1080, in a prototype build.
[Figures](evidence/live-922-verification-20270102.json).

- **Qualcomm's driver.** `neuron_import=auto` found that the driver has no
  `VK_EXT_external_memory_dma_buf` and opened nine Android buffers. No list of GPUs or
  drivers was involved. Neuron+ ran 30 → 60 (×2, 4.10 ms on the NPU) on the title screen,
  and 30 → 120 (×4) there and outdoors, with 5.09 and 5.75 ms.
- **Turnip.** `neuron_import=ahb` cost the GPU the same as DMA-BUF: 78 % busy at 608 to
  615 MHz for 30 → 120 in both cases.

An unpatched Turnip 2.0.0 in the game can hang the GPU while Qualcomm's driver draws
the display. That happened with frame generation off, so it is not caused by the import.

## Limits

- One device: stock driver build `69e13475cb` (version 2150252597), and Turnip on
  the same Adreno 740. Other Adreno generations are admitted by the same gates but have
  not been run.
- The comparison of every pixel used no game and no display. Its direct blit was
  recorded 1:1, with the linear filter the presenter may ask for.
- The live run was a prototype. No release contains this import yet.

## Why a layout check

Gralloc decides how these buffers are stored. The Qualcomm sources for
[sm8550](https://github.com/LineageOS/android_hardware_qcom_display/blob/lineage-20.0-caf-sm8550/gralloc/gr_utils.cpp)
and [sm8450](https://github.com/LineageOS/android_hardware_qcom_display/blob/lineage-20.0-caf-sm8450/gralloc/gr_utils.cpp)
turn compression off for RGBA8 once a CPU usage flag is set, which the
worker's planes have. Their stride still depends on the GPU library and the
family, and a vendor can ship something else. Vulkan promises nothing about
either. So the stride must equal the width, and the pixels are looked for where
the NPU will read them.

## Evidence

The [logs](evidence/neuron-planes.json) hold each run as printed, line by line and without
process IDs. Workers came from
the development workspace's mode 70 export at `551cb126`. SHA-256 of the 720p and 1080p
skeletons: `88fd8a88…` and `85c16e7b…`. Turnip: `6cefa028…`.
