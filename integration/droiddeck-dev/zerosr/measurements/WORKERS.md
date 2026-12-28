# Lab 13 and continuous ZeroSR on matched renders · 26 December 2026

**Both networks improve on their predecessors.** Across 248 matched
1080p renders, current GPU beats Lab 13 Full on 244 image and 218 motion
comparisons. The current NPU beats Lab 13's own worker on 248 and 243.
The NPU results assume every reply arrives on time. The
[recorded game windows](PANEL.md) show where the ranking changes,
especially against the GPU specialist at 2×.

## Complete paths

Each comparison shares input pixels, source order, phase labels,
64-sample truth, reference motion and surface IDs. Lower RMS errors are
better. Values are means of within-case percentage changes. Detail is
the change in aligned high-frequency contrast in percentage points.
VMAF and VMAF NEG are point changes. The last column counts improvements.

| Input | Route | Pairs | Image | Motion | Detail | VMAF | NEG | Lower image / motion |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| Single | GPU | 76 | −4.52% | −5.21% | +2.66 | +1.21 | +1.19 | 76 / 75 |
| Single | NPU | 76 | −8.44% | −10.24% | +2.52 | +0.88 | +1.14 | 76 / 76 |
| Jitter | GPU | 76 | −6.57% | −7.93% | +4.95 | +1.84 | +2.11 | 74 / 70 |
| Jitter | NPU | 76 | −9.21% | −12.07% | +4.49 | +1.51 | +1.99 | 76 / 74 |
| Single, 2 × 2 AA | GPU | 48 | −4.88% | −1.23% | +5.54 | +3.05 | +2.70 | 47 / 30 |
| Single, 2 × 2 AA | NPU | 48 | −7.53% | −5.05% | +7.24 | +3.18 | +2.92 | 48 / 48 |
| Jitter, 2 × 2 AA | GPU | 48 | −7.46% | −6.79% | +6.96 | +2.63 | +2.63 | 47 / 43 |
| Jitter, 2 × 2 AA | NPU | 48 | −8.91% | −8.94% | +8.10 | +2.56 | +2.61 | 48 / 45 |

The 76 cases include the 24 core cases, 24 challenge cases, 16 at
other sizes or frame rates, eight with a pause and four one-pixel
neighbors. Only core and challenge include AA. These repeated camera
views test specific failure modes. They do not represent 76 games.
See the [sampling and scoring details](CONTINUOUS.md#image-quality-at-1080p).

### Exact 2× and 1.5× inputs

At these ratios use the actual specialist for each release path.
Each single and jitter row has seven cases. Each AA row has four.

| Scale and input | GPU image / motion | NPU image / motion | NPU VMAF / NEG |
|---|---:|---:|---:|
| 2× single | −3.31% / −5.26% | −7.91% / −13.07% | −0.41 / +0.32 |
| 2× jitter | −3.50% / −8.71% | −6.69% / −15.46% | +0.97 / +1.61 |
| 2× single, AA | −2.90% / +0.49% | −4.97% / −7.77% | +3.36 / +3.12 |
| 2× jitter, AA | −4.26% / −7.58% | −4.90% / −13.79% | +2.43 / +2.36 |
| 1.5× single | −2.98% / −1.95% | −6.94% / −8.12% | +2.39 / +2.24 |
| 1.5× jitter | −6.23% / −2.19% | −8.77% / −6.75% | +2.64 / +2.91 |
| 1.5× single, AA | −4.85% / +0.89% | −6.85% / −3.22% | +3.69 / +3.33 |
| 1.5× jitter, AA | −9.23% / −5.69% | −10.74% / −7.96% | +3.15 / +3.31 |

The 2× single-frame NPU loses 2.83 points of aligned contrast despite
improving both RMS errors in all seven cases. Four-phase `forest_rest`
at 1.5× is the one specialist NPU motion loss (1.9304 to 1.9781).
With AA the GPU loses single-frame motion in six of eight cases.

## Isolating the networks

Run the old corrections through the [same reconstruction filter](../tests/resolve/network_control.py)
as the new networks. Use 0% extra single-frame sharpening and 20% on the
jitter display. The previous table used 20% for the release in both modes.
The NPU controls reuse the release's reply bytes. At zero correction,
the GPU and worker controls give identical images including startup at
960 × 540, 1280 × 720 and 1365 × 767, with and without jitter.

| Same filter | GPU image / motion | NPU image / motion | Lower motion, GPU / NPU |
|---|---:|---:|---:|
| Single | −3.91% / −5.10% | −8.31% / −11.05% | 70 / 76 of 76 |
| Jitter | −2.99% / −4.09% | −5.91% / −9.05% | 67 / 74 of 76 |
| Single, AA | −3.72% / −1.29% | −6.44% / −5.56% | 32 / 48 of 48 |
| Jitter, AA | −4.09% / −0.24% | −5.48% / −2.75% | 24 / 44 of 48 |

The filter accounts for much of the GPU's jitter gain. At the two exact
ratios with jitter and AA, GPU motion error **rises 2.04%** on average
with the filter held fixed. All eight increase. The complete path lowers
it by 6.64%. The one image loss for the NPU network under the same filter
is 2× `forest_walk` with jitter and AA (+0.09%). Treat network and filter
changes separately when deciding which weights to keep.

## How closely does the old worker match the Thor?

Compare the Lab 13 integer reference plus laptop Vulkan to the
[archived Lab 13 HTP readbacks](evidence/temporal/lab13-device.json).
The checks include the frame preceding the scored interval. The RMS
columns show the largest absolute percentage difference in a case.
The RGB columns pool absolute 8-bit channel differences across pixels.

| Worker | Cases | Image | Motion | RGB mean | RGB 99.9th | Largest RGB |
|---|---:|---:|---:|---:|---:|---:|
| 1.5× or 2× specialist | 12 | 0.076% | 0.140% | 0.215 | 5 | 89 |
| Grid Lite features | 58 | 1.061% | 3.161% | 0.203 | 6 | 126 |

The largest general-worker motion discrepancy occurs on a paused
481 × 271 town scene with jitter. Aggregate scores can agree even with
local differences in the history. The check covers two platforms and
two renderers and cannot isolate HTP rounding. It says nothing about
the current worker's [live coverage](COVERAGE.md) or timing.

## Reproduction

Use the [replay instructions](../temporal_bench/README.md#qualifying-spatial-defaults).
The old worker uses the released plan and quantization from
`dd-zero-13` (`b40c3fca`) with [specialist_ref.py](../spatial/specialist_ref.py)
for 44 exact-ratio cases and [grid_features.cpp](../spatial/grid_features.cpp)
for the other 204. Each of the 248 inputs has a distinct correction stream.
The tests cover 8,832 frames per path, including 5,360 scored frames.
The [paired data](evidence/temporal/workers-26.json) bind each source set,
reply, readback and trace to the corresponding render and video evidence.

~~~sh
data=measurements/evidence/temporal/workers-26.json
for pair in gpu npu network-gpu network-npu filter-npu routes
do
  python3 temporal_bench/worker_pairs.py "$data" --pair "$pair"
done
python3 temporal_bench/worker_pairs.py "$data" --agreement
python3 temporal_bench/worker_pairs.py "$data" --size 960x540 --cases
~~~

Use `--group core`, `--size special` or `--size general` to select a subset.
The [video comparison](PERCEPTION.md) flagged 13 Full rerenders at
1280 × 720. The common-filter Full control also gave eight different
hashes among 96 earlier runs. All four reported render fields stayed
within 0.0001. Use `--original-only` to omit each comparison's rerenders.
The remaining GPU image / motion changes are −4.62% / −5.41% single
and −6.48% / −8.42% with jitter for the complete paths.
