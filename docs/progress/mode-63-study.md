# Mode 63 on camera turns and recorded gameplay

[OpenMW comparisons](README.md) · [Controlled camera data](camera-63.csv) · [Grid measurements](grid-63.csv) · [Recording data](recordings-63.csv)

Across 7,360 interpolated images from recordings, mean absolute RGB error fell from **5.7183 to 5.7157**. Two recordings account for most of the difference. The largest gains came in a separate OpenArena test that deliberately included fast turns without camera translation. At very wide angles, the average improved even as some square boundaries got stronger.

These are offline scalar results for the [mode 63 worker](https://github.com/daniel-h-0/zerofg-neuron-plus/tree/c0b30803864f0058f118faa22b9f48cfd056b504/bench/resident/adaptive) and the [paired recording scorer](https://github.com/daniel-h-0/zerofg-neuron-plus/blob/f9092e7a4d6930822292a8606501b92cbd31c01b/examples/footage.cpp). Both modes receive the same endpoints. The scorer keeps the intervening real frames for comparison. RGB error is the mean absolute difference per channel out of 255. Each generated image has equal weight. These runs do not measure device speed, power or presentation latency.

## Square boundaries

In the 422 fixed-origin images at horizontal fields of view of 155° or more, mean RGB error fell from 6.19 to 3.58. At the same time, the jump in brightness error across 32-pixel boundaries rose from 57.05 to 80.49 squared levels. The largest jump for mode 63 was at the midpoint of the tile.

![Measured error changes at all 32 offsets, with four peaks in mode 63](../figures/grid-63.svg)

| Offset in pixels | Mode 62 | Mode 63 |
|---|---:|---:|
| 0, tile boundary | 57.05 | 80.49 |
| 8 | 46.89 | 73.22 |
| 16, midpoint | 53.43 | 80.55 |
| 24 | 46.28 | 72.18 |
| 31, just before the next tile | 40.60 | 38.23 |

The peaks are eight pixels apart. The [projection code](../../bench/resident/adaptive/project.h#L465-L497) can divide tiles into strips 8, 16 or 32 pixels wide and 4, 8 or 16 pixels tall. That makes strip sampling worth testing. This measurement combines both axes and all rendering paths. It cannot identify the cause of an individual patch. To isolate sampling, hold the fitted motion and source selection constant, vary only the strip size, and compare horizontal and vertical jumps separately.

### Effect of field of view

| Fixed viewpoint | Images | RGB error, 62 → 63 | At boundary, 62 → 63 | Inside, 62 → 63 |
|---|---:|---:|---:|---:|
| Below 90° | 248 | 7.020 → 5.456 | 52.36 → 48.06 | 38.21 → 35.48 |
| 90° through 125° | 134 | 5.923 → 4.571 | 62.81 → 52.87 | 38.11 → 36.29 |
| Above 125° | 662 | 5.641 → 3.377 | 58.04 → 68.86 | 37.11 → 37.49 |

The chart uses a subset of the last row. For each output pixel, compute signed brightness error as `(ΔR + 2ΔG + ΔB) / 4`. Subtract the error of the left neighbor and square the difference. Repeat for the neighbor above. Group horizontal steps by the right pixel’s X coordinate modulo 32 and vertical steps by the lower pixel’s Y coordinate modulo 32. Skip missing neighbors. Average the squared differences in each group within each image, then average images.

In [grid-63.csv](grid-63.csv), `p0` is the boundary and `p1` through `p31` are individual interior offsets. `interior` pools all valid interior steps before averaging images. Measuring error against a reference helps distinguish a reconstruction seam from an edge already present in the scene.

## Controlled OpenArena replay

The [12 camera suites](camera-63.csv) include 720p and 1080p renders at ×2, ×3 and ×4. The scorer checks the realized poses and lenses after rendering. In the CSV, `gap=0` pools each suite. Use the pooled rows or the individual multipliers, never both at once. Count cuts and camera fits once per endpoint pair. The `inputs_sha256` and `scores_sha256` columns identify the input manifest and per-image measurements by SHA-256.

| Camera motion | Pairs | Images | RGB 62 | RGB 63 | Lower / higher error | Resets, 62 → 63 |
|---|---:|---:|---:|---:|---:|---:|
| Rotation at a fixed origin | 540 | 1,044 | 6.0050 | 4.0239 | 852 / 133 | 11 → 5 |
| Translation and controlled turn | 144 | 288 | 10.0116 | 9.7194 | 107 / 13 | 9 → 8 |
| Game camera with prescribed lens | 72 | 144 | 7.1192 | 7.1180 | 21 / 5 | 1 → 1 |
| Game camera with changing zoom | 72 | 144 | 5.1737 | 5.1737 | 0 / 0 | 0 → 0 |
| All | 828 | 1,620 | 6.7424 | 5.4136 | 980 / 151 | 21 → 14 |

Ties are omitted from the lower and higher counts. Mode 63 produced 9,994,441 fewer pixel errors of at least 64 levels on any RGB channel. Its largest per-image increase in mean error was 0.244 on `turnhd`, pair 63, phase 2.

### Camera guidance for ZeroSR

On 540 fixed-origin pairs, mode 62 supplied 309 camera guides. The 95th-percentile reprojection error exceeded four input pixels on 30 of those. Mode 63 supplied 447 guides and none crossed that threshold. It omitted the other 93. The test samples overlapping camera rays every 32 pixels. It measures the camera component only. Local motion and the final [720p field received by ZeroSR](../../bench/resident/adaptive/stack/README.md) need separate checks. No upscaling gain follows from the guide count alone.

### Fixed and changing HUD pixels

The HUD test compares matching renders with and without the overlay. A visible position differs by at least 16 levels on any RGB channel in the withheld render. A stable position changes by less than 16 levels on every channel between the two HUD-on endpoints. This classification can include background motion through translucent graphics.

| Suite | Stable RGB error, 62 → 63 | Changing, contrast 16–63 | Changing, contrast ≥64 |
|---|---:|---:|---:|
| Panel, 720p | 4.385 → 3.137 | 20.551 → 23.464 | 36.954 → 35.667 |
| HUD, 720p | 4.053 → 3.351 | 22.510 → 24.483 | 39.484 → 41.105 |
| Panel, 1080p | 3.217 → 2.484 | 20.285 → 23.182 | 32.525 → 36.290 |

Stable regions improved in all three runs. Five of the six changing subsets got worse. The table comes from a separate paired HUD diagnostic. The camera CSV reports whole images and does not contain these pixel subsets.

## Recorded gameplay

The [recording table](recordings-63.csv) covers 38 recordings at 40 recording and resolution combinations. For each combination, the central and offset samples each contain four 13-frame windows. The windows share no source frames at that resolution. Each window supplies 13 pairs and 23 predictions across the three multipliers. The same withheld frame can be scored at different spacings.

| Sample | Images | RGB 62 | RGB 63 | Improved / worse | Fewer severe pixels |
|---|---:|---:|---:|---:|---:|
| Central | 3,680 | 5.573615 | 5.570487 | 303 / 88 | 54,353 |
| Offset | 3,680 | 5.862973 | 5.860849 | 320 / 165 | 46,483 |
| Combined | 7,360 | 5.718294 | 5.715668 | 623 / 253 | 100,836 |

Across 4,160 pairs, the number using whole-frame projection rose from 282 to 285. Both modes reset on the same two pairs. Excluding recordings 5 and 7 leaves mean errors of 5.836707 and 5.836106.

- On recording 7, frame 891 at ×3, mode 63 used projection. Error fell by 4.26 and 4.61 levels on the two generated frames.
- On Red Eclipse Institute (5), frame 808 at ×4, projection reduced error on all three phases by 1.72, 2.17 and 2.14 levels.
- On Red Eclipse Octavus (6), frame 452 at ×4, both versions projected. Mode 63 increased error by 0.216, 0.303 and 0.237 levels.

In 541 changed images, neither version had a valid camera fit. The scorer checked the 136,652 changed pixel positions in these images against the fixed display mask. The recording CSV lists the source file digest, decoded window digest and combined score digest. The latter covers each complete score CSV in window order, including headers. Negative `severe_delta` means fewer large errors.

## Execution checks

The v73 simulator ran the 720p `valley` and 1080p `gladehd` checks. Both host and DSP worker builds passed in the research workspace. Those checks establish execution on the selected fixtures. All image measurements above come from the scalar renderer. The existing [OpenMW viewer](README.md) uses a separate game and shows selected crops.
