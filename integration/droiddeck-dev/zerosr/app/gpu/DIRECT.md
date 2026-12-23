# ReallyZero RGBA8 output

On a storage-capable RGBA8 destination, ZeroFG writes the generated frame directly.
The control removes the storage bit from the output descriptor. ZeroFG then
renders to its 10-bit temporary and blits into the destination. In the mixed-phase
check the control destination also lacks storage usage at allocation.
Both arms run the same DD Grid and ReallyZero code with the same source inputs.

Run the [Linux check](README.md) with synchronization validation enabled.
`probe_direct` masks RGBA8 storage support for one engine, counts blits, and
compares every channel against an unmasked run. A successful run has one
blit per generated frame on the masked route and zero on the direct route.

## Thor timings

These measurements used the original PR 6 backport (`40eee739` on
`1e4b887c`). The [current export](README.md#engine-and-abi) includes later
DenseFlow and HUD changes.

Adreno 740 with the listed DroidDeck Turnip drivers, 1920×1080 output.
Vulkan timestamps cover spatial Grid and one ReallyZero generation.
Savings are median paired differences in microseconds. Each pair uses
the same frame position in adjacent blocks of four inputs. The order
alternates ABBA or BAAB after warmup.

| Turnip and source | Pairs | FG saved (µs) | Grid + FG saved (µs) |
| --- | ---: | ---: | ---: |
| 1.7.0 · F1 720p Lite | 24 | 127.9 | 152.3 |
| 1.7.0 · F1 720p Full | 24 | 123.3 | 156.4 |
| 1.7.0 · Pan 540p Lite | 24 | 80.0 | 78.9 |
| 1.7.0 · Pan 540p Full | 24 | 77.6 | 81.8 |
| 1.7.0 · Mixed phases 720p Lite | 24 | 138.0 | 131.8 |
| 1.7.0 · Synthetic 720p Lite, BAAB | 24 | 127.8 | 114.5 |
| 1.2.0-thor · F1 720p Lite, BAAB | 40 | 118.0 | 110.3 |
| 1.6.0 · F1 720p Lite, BAAB | 40 | 127.5 | 119.6 |
| 1.7.0 · F1 720p Lite, BAAB | 96 | 119.0 | 115.9 |

All 320 paired FG measurements were faster. Across 36 scored generations,
every real-frame hash matched and the largest RGB difference was 1/255.
Mean absolute RGB difference was at most 0.040/255. Alpha matched exactly.
The standard and lab exports retained the stock RC7 ABI.

Image checks restart the motion estimator before each arm and score four
outputs per case. The mixed sequence cycles 0.50, 0.25, 0.50 and 0.75.
These are offscreen measurements with fences between submissions. They
exclude presentation, concurrent game work and device startup. The local
game frames and instrumented executable are outside the source patch.

Instrumented arm64 executable SHA-256
`3740c3f6ecb0f13691d98fbd219428f1d032c353ec6c20cbde702ad81100362d`
