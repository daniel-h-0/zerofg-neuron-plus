# Spatial Grid input

When jitter is disabled, the first Grid pass and spatial reconstruction can
both sample the compositor's scene. This removes one same-size input blit.
The scene descriptor stays with its image across queued frames. Grid still
runs every draw, including when the same image receives new contents.

This path requires a matching SDR RGBA8 scene and an active GPU Grid model.
A missing descriptor, pipeline failure, active dump or temporal setting uses
the original copy and shader. HTP keeps its separate history and output path.

Run [the full effects test](../../suite/host_chain.py) from this directory on a
patched DD export under Linux with Vulkan synchronization validation.

```sh
python3 ../../suite/host_chain.py "$DD" -I "$VK_INCLUDE" --cc clang
```

It counts copies on both
sides of a simulated pipeline-layout failure, checks changed content in a reused
image, switches scales, and tests the extended-format and PQ gates. The
[shader check](check.py) builds `JSR_SPATIAL_ONLY=1 JSR_SCENE=1` from the
same source as the other variants. The standalone resolve benchmark retains
the historical one-set shader. Test the second descriptor through the effects chain.

## Thor timings

Adreno 740 with the listed DroidDeck Turnip drivers, 1920×1080 output.
Vulkan timestamps cover spatial Grid and one ReallyZero generation.
Savings are median paired differences in microseconds. Each pair uses
the same frame position in adjacent blocks of four inputs. The order
alternates ABBA or BAAB after warmup.

| Turnip and source | Pairs | Grid saved (µs) | Grid + FG saved (µs) |
| --- | ---: | ---: | ---: |
| 1.7.0 · F1 720p Lite | 24 | 55.9 | 54.1 |
| 1.7.0 · F1 720p Full | 24 | 56.5 | 61.8 |
| 1.7.0 · Pan 540p Lite | 24 | 22.9 | 23.2 |
| 1.7.0 · Pan 540p Full | 24 | 24.1 | 25.6 |
| 1.7.0 · Mixed phases 720p Lite | 24 | 42.8 | 35.9 |
| 1.7.0 · Synthetic 720p Lite, BAAB | 24 | 47.9 | 50.9 |
| 1.2.0-thor · F1 720p Lite, BAAB | 40 | 48.3 | 44.8 |
| 1.6.0 · F1 720p Lite, BAAB | 40 | 53.3 | 51.7 |
| 1.7.0 · F1 720p Lite, BAAB | 96 | 52.4 | 52.4 |

Grid ran faster in 298 of 320 pairs. Across 36 scored generations, the
real-frame hashes matched and all generated
bytes matched. The lazy shader adds 5,008 bytes of SPIR-V. The timing omits its
one-time compilation. ZeroFG direct output was enabled in both arms except for
the mixed-phase test, where both used a transfer-only destination.

Image checks restart the motion estimator before each arm and score four
outputs per case. The mixed sequence cycles 0.50, 0.25, 0.50 and 0.75.
These are offscreen measurements with fences between submissions. They
exclude presentation, concurrent game work and device startup. The local
game frames and instrumented executable are outside the source patch.

Instrumented arm64 executable SHA-256
`93f48d0dc5365fecb6243bdce179d4ad46c8e3590aa76d50e8f4fdc533be1b00`
