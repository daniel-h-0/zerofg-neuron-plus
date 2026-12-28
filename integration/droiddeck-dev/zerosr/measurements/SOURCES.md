# When to use projection jitter · 26 December 2026

**Use the single-frame profile when the input is already smooth.**
The clearest reason to try jitter is visible crawling on directly
rendered edges. Even there, motion error fell on 18 of 24 paths per
route. Be sure to try a slow pan.

## R8 on the same cameras · 27 December

The [R8 display](RAMPS.md) still benefits from jitter on direct
renders, and loses ground on soft input. With direct samples, adding
history and 20% display sharpening cuts image error by 10.19% on GPU
and 9.34% on the NPU reference. Motion error falls by 1.63% and 1.34%.
With soft input, image error rises by 1.30% and 2.48%. Median motion
error rises by 47% and 49% across the same 24 paths.

Against **Lab 13 Full in the same mode**, both routes improve the
mean on all four input types. Here each type has equal weight. Count
each camera four times, once per input. Full uses its own tracker.

| R8 profile | Image error | Motion error | Lower image / motion error out of 96 |
|---|---:|---:|---:|
| GPU single | −4.66% | −1.87% | 96 / 67 |
| NPU single | −6.94% | −4.49% | 96 / 84 |
| GPU jitter | −9.60% | −8.34% | 95 / 83 |
| NPU jitter | −10.95% | −10.19% | 96 / 89 |

The source types are correlated. These changes compare complete
display paths. See [the pan test](PAN.md) for a sharp 1.5× case
where Full wins, and [the stills](LUMA.md) for matched filters.

### Where the change enters

The biggest increase in motion error on soft input is already visible
when displaying just one spatial estimate at each shifted sample
position. This happens on **all 24 paths**, even with the learned
correction set to zero. History brings the error back down on 23 paths
on GPU and 21 on NPU. On only three and one respectively does it
beat the centered picture. Turning off extra sharpening helps a little.
The main penalty remains.

Each number is mean motion RMS in levels out of 255. It measures the
change in blurred error along the reference motion. A lower number
means steadier reconstruction.

| Input | Correction | Centered | Placed | History | History + 20% |
|---|---|---:|---:|---:|---:|
| Direct | Neutral | 3.306 | 4.417 | 3.066 | 3.071 |
| Direct | GPU | 3.154 | 4.221 | 2.950 | 2.955 |
| Direct | NPU | 3.014 | 4.043 | 2.820 | 2.825 |
| Soft | Neutral | 0.906 | 1.427 | 1.250 | 1.255 |
| Soft | GPU | 0.885 | 1.452 | 1.227 | 1.233 |
| Soft | NPU | 0.868 | 1.440 | 1.224 | 1.229 |

On **direct** inputs, history improves on placement alone in all
24 cases and beats centered rendering on 18 with each network.
A ratio of the table means gives more weight to difficult clips.
Percentages above average the per-clip ratios instead.

- **Centered** uses centered rendering and one spatial draw.
- **Placed** uses the four shifted inputs and the tracker. After
  lock, draw the current sample with the single-frame filter at its
  inferred position. Leave fixed overlays in place. The host shader
  writes the usual history but replaces the displayed picture.
- **History** runs the full R8 reconstruction on the same inputs.
  The display filter also changes between Placed and History. Their
  difference includes more than the contribution of older taps.
- **History + 20%** changes only display sharpening. All earlier
  columns use 0%. Neutral supplies four bytes of 128 per input pixel
  and keeps the quiet-area filter on.

The [1,152 results](evidence/temporal/phase-cost-27.json) cover
24 cameras, four inputs, three corrections and four displays. Frame
14 starts scoring. All measured four-phase draws had the right
order. Every requested correction was available. These are laptop
Vulkan results with integer NPU replies.

### Repeating the R8 comparison

Run from ZeroSR. Use the renderer, scorer and integer reference
identified in the [camera bank](evidence/temporal/sources-26.json),
the R8 host chain at `a9024e6f`, the same staged DroidDeck C++ tree
and the NDK 28.2 shader tools. The first command reads saved scores.
The other two build the test shader in a temporary copy and repeat
one camera. Omit `--index 3` to regenerate all 24.

```sh
python3 spatial/phase_cost.py measurements/evidence/temporal/phase-cost-27.json
python3 tests/resolve/current_sample.py "$cpp" "$tools" "$work/current"
python3 spatial/phase_cost.py "$work/repeat.json" --index 3 \
  --run "$render" "$score" "$knots_ref" "$chain" "$work/current"
```

The builder checks that the compiler first reproduces the original
embedded shader. Fresh renders of cameras 0 and 3 reproduced every
output hash and score on both cameras (96 comparisons).
Use `--centered` on the builder only for a coordinate
check. It ignores the offset on the same shifted inputs. To check
the spatial draw, compare those frames with `temporal=0` on the
same input bytes. In twelve checks on cameras 0 and 2 (soft and
direct, all three corrections), fewer than 0.09% of channel values
differed after warmup. The largest difference was one level.

The tables below preserve the 26 December results before R8.

## Change from Lab 13 Grid Full

Each cell gives image / motion error, in percent. Lower is better.
These are means of 24 paired changes, using the [same definitions
and defaults as the 1080p sweep](CONTINUOUS.md#image-quality-at-1080p).
Here the output is 1280 × 720. All four inputs share each camera,
its 64-sample target, surface IDs and motion. The laptop runs Vulkan
and supplies the NPU's integer reference result for every picture.

| Input | GPU single | NPU single | GPU jitter | NPU jitter |
|---|---:|---:|---:|---:|
| Direct | −3.98 / −4.99 | −6.97 / −9.22 | −6.66 / −7.46 | −8.61 / −11.30 |
| Coverage | −4.16 / −0.62 | −5.71 / −2.80 | −8.33 / −5.01 | −9.17 / −6.25 |
| Soft | −7.94 / +0.04 | −10.48 / −1.19 | −14.91 / −15.29 | −16.28 / −15.39 |
| Native | −2.70 / −1.77 | −4.80 / −4.69 | −6.83 / −4.86 | −8.07 / −7.04 |

GPU reduced image error on 191 of 192 comparisons. The exception was
the jittered forest pan at 959 × 539 on the native source (+0.46%).
The NPU reference improved all 192. The four sources share content,
so these counts describe coverage, not 192 independent experiments.

Against **FSR 1 at 20%**, direct single-frame image / motion error fell
8.65 / 9.74% on GPU and 11.48 / 13.75% on NPU. FSR retained 3.75 / 4.45
points more aligned contrast and scored 1.68 / 1.74 points higher on
VMAF. See [the contrast sweep](PERCEPTION.md) for that tradeoff.

## Change from each route's own single frame

| Input | GPU image / motion % | NPU image / motion % | Lower motion, GPU / NPU |
|---|---:|---:|---:|
| Direct | −9.86 / −1.55 | −8.96 / −1.17 | 18 / 18 |
| Coverage | −4.44 / +3.23 | −3.75 / +4.17 | 14 / 12 |
| Soft | +2.09 / +79.42 | +3.32 / +80.64 | 3 / 1 |
| Native | −6.56 / −3.10 | −5.75 / −2.45 | 19 / 19 |

Soft starts with very little flicker. Its mean absolute motion RMS
went from 0.887 to 1.236 on GPU and 0.870 to 1.232 on NPU. The median
paired increases were 47% and 48%. Small denominators magnify the
mean percentages. The direction remains clear. A four-phase improvement
over Lab 13 alone cannot tell us when to enable jitter.

## Reproduction

Direct renders once per input pixel. Coverage resolves a 2 × 2 render
before scaling. Soft blurs and resamples the reference. Native resamples
one unfiltered output-resolution render. The last two probe sensitivity
to filtering. Neither simulates a game's temporal AA. Resampling holds
the HUD centres fixed. Frame 14 starts scoring on each 36- or 48-frame
sequence, including the previous frame for differences.

From the ZeroSR directory, run these against the [864 saved
comparisons](evidence/temporal/sources-26.json). The extra columns give
differences in VMAF, VMAF NEG and XPSNR in dB for each plane.

```sh
for ref in lab single previous fsr; do
  python3 spatial/paired.py measurements/evidence/temporal/sources-26.json --host --against "$ref"
done
python3 spatial/input_sweep.py "$render" "$score" "$chain" "$knots_ref" "$lab13" "$c9" --index 3
```

Omit `--index` for all 24. Use the [host build](../temporal_bench/README.md)
with the Lab 13 DroidDeck source, the development chain and integer
reference at `454c9967`, Lab 13 Grid Full and the [C9](../spatial/C9.md)
chain. Instrument the older chains to print the Grid dispatch count
as the current replay does. The runner checks that count, order,
temporal lock and phase before scoring. It needs Python with NumPy,
Pillow and OpenCV, and FFmpeg with libvmaf and XPSNR.
