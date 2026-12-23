# ZeroSR Temporal Detail

This filter belongs to the older four-phase resolve (`tsr=0`). Since 2026-12-21
the default is the [accumulator](../temporal_bench/README.md) (`tsr=1`), which does
not use `temporal_detail` for the picture.

With `tsr=0`, use **Detail** with temporal NPU SR when lettering shimmers or a wire
appears to pulse as the camera starts moving. Leave **Standard** selected
for the lowest cost. Both modes need trustworthy jitter samples. Neither
can correct a mismatch between the image and its reported sample position.

## Filter

The upscaler predicts a brightness adjustment for each output pixel. The
compositor also reconstructs a color from five samples of the input. At a
thin stroke, clipping that color to the neighborhood and then adding the
adjustment can push it beyond the edge a second time.

Detail lets the adjustment cancel overshoot before clipping. On strong
edges and isolated strokes it halves any remaining excursion. All three
color channels use the same weight. A fully anchored stroke uses the
same rule on either side of the camera threshold, even when the block
around it is moving. This avoids a visible step as a pan begins.

This change applies to the direct cell shader only. It adds no texture
reads, history buffers, or passes. Offset samples, missing corrections,
unlocked history, GPU Grid, Standard and spatial modes retain their
previous reconstruction.

## Thor replay on DD Turnip 1.7.0

The reference is the earlier **Detail** shader with the joint lettering
guard. The replay used the same phases, motion, histories and supplied
corrections for each shader. Jump is the RMS change in signed error
between frames, in levels out of 255. Lower is steadier.

| Input → 1080p | Fixed text MAE | Text jump | Wire jump, RGSS4 | Wire jump, 2×2 | Entry into a turn |
|---|---:|---:|---:|---:|---:|
| 540p | 14.173 → 14.001 | 1.282 → 1.223 | 0.291 → 0.208 | 0.327 → 0.235 | 3.824 → 3.777 |
| 720p | 6.796 → 6.441 | 0.914 → 0.868 | 0.294 → 0.210 | 0.281 → 0.197 | 3.251 → 3.211 |

All 52 camera-switch measurements at each scale improved in both replay
orders. The frozen controls stayed at zero. The gain depends on the
scene. At 720p, moving lettering changed by less than 0.001 level and the
three-frame Quay crop gained just 0.0016 dB. On the 540p wire region,
reconstruction PSNR fell 0.006 dB while flicker fell 28%.

The full comparison covered 1,032 paired cases across four shader pairs,
including two experimental alternatives. It reported no validation flags.
The added GPU time over the reference was **19–44 µs** across the tested
scenes. This range uses per-scene medians of 15 balanced blocks in each
order. It measures the resolve on one Adreno 740. The replay supplies
the correction, so these timings exclude NPU inference and game work.
Live history lock and presentation cadence need separate checks.

The matching shader has SHA-256
`0e39393467cdfc75860af021a33c4e79c49c0bc4b7b94bd31092c881a08a9ff6`.
