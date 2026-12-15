# OpenMW patch errors in modes 65 and 66

[**Open the offline viewer**](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/grid-66-replay/Neuron-Patches-66.html) · [Measurements](measurements.json) · [Run the tools](../../../examples/clip_quality.md#grid-measurements) · [Larger crops](../seams/README.md)

The worst sampled 32 × 32 patch stayed identical in all six runs. Three were on projected frames, two used camera guidance and one was on a cut. The [mode 66 blend](../../algorithm.md#mode-66-local-motion) only changes local motion. The worst regions in these clips lie outside its reach.

## Wheel ×4, frame 2

The full frame improved from 20.5553 to 20.5463. At (560, 368), 658 of the 1,024 pixels changed and the patch error rose by 3.8870 levels. The viewer outlines the exact square inside each 160 × 96 crop. Select **Show error** to compare a mode to the reference or **Δ ×5** to see which pixels differ between modes.

Mode 65 · 115.8558 | Mode 66 · 119.7428 | Withheld frame
:---:|:---:|:---:
![Mode 65](wheel4-loss-65.png) | ![Mode 66](wheel4-loss-66.png) | ![Original game frame](wheel4-loss-ref.png)

## Wheel ×4, frame 18

At (704, 336), 407 pixels changed. Error fell in both the patch and the full frame.

Mode 65 · 29.8978 | Mode 66 · 27.9375 | Withheld frame
:---:|:---:|:---:
![Mode 65](wheel4-gain-65.png) | ![Mode 66](wheel4-gain-66.png) | ![Original game frame](wheel4-gain-ref.png)

## Drum ×4, frame 11

At the top left, a vertical streak extends into the sky. The whole replay averaged 1.31691, yet the square at (16, 32) averaged 109.3766 in both modes.

Mode 65 · 109.3766 | Mode 66 · 109.3766 | Withheld frame
:---:|:---:|:---:
![Mode 65](drum4-worst65-65.png) | ![Mode 66](drum4-worst65-66.png) | ![Original game frame](drum4-worst65-ref.png)

## Worst sampled squares

The scores are mean absolute RGB error out of 255. Smaller is better. Each clip average covers every generated image between complete pairs. We searched squares at 16-pixel intervals including the outer edges, then retained the largest error across all generated images in each run. Coordinates are zero-based. A square is the measurement window. Its dimensions alone do not establish the shape or cause of an artifact.

Replay | Clip error, 65 → 66 | Worst square, both | Frame | Top left | Path
---|---:|---:|---:|---:|---
| Wheel ×4 | 26.67386 → 26.66762 | 207.2031 | 10 | (256, 208) | Scene cut |
| Heel ×4 | 13.52826 → 13.52615 | 194.8561 | 17 | (320, 256) | Camera guide |
| Drum ×4 | 1.31691 → 1.31691 | 109.3766 | 11 | (16, 32) | Camera projection |
| Dive ×4 | 4.31465 → 4.31465 | 64.8304 | 17 | (1248, 128) | Camera guide |
| Skiff ×4 | 0.94242 → 0.94242 | 13.5570 | 19 | (208, 288) | Camera projection |
| Wheel ×2 | 2.62290 → 2.62290 | 104.8630 | 13 | (1248, 64) | Camera projection |

Only Wheel ×4 and Heel ×4 had output changes. The viewer adds the largest local gain and loss for each. These examples deliberately select extremes. At each location the two scores use the same pixels and frame.

## Grid and time measurements

On Wheel ×4, the root mean square jump in brightness error at grid position 0 rose from 13.6352 to 13.6427. At position 16 it fell from 13.4728 to 13.4721. Heel ×4 moved in the same directions. The corresponding changes were small, and neither clip shows a consistent reduction at both grid boundaries. The time score fell from 50.0425 to 50.0421 on Wheel ×4 and from 29.9788 to 29.9762 on Heel ×4.

The [definitions](../../../examples/clip_quality.md#grid-measurements) cover all 32 positions. The scores can respond to camera motion and ordinary scene edges. They do not isolate visible flicker or prove a tile boundary caused a defect.

## Replay checks

The scalar 720p renderer came from [mode-66-gallery](https://github.com/daniel-h-0/zerofg-neuron-plus/tree/mode-66-gallery), research build `906b13da`. Its SHA-256 is `cef2599ce02fc447d09a0034787d03bca94ca6df93f0f3ced70d9bd97ef8c5bd`. The diagnostics use research revisions `a50a0d96` and `ba8ce314`. This release changes the analysis tools only. These are desktop results.

We checked the full 24-frame source hashes, used frames 0–20 for ×4 and 0–22 for ×2, and verified all 86 generated slots. Each comparison used the exact closing endpoint. The original game frames supplied the references. The output streams for modes 64, 65 and 66 reproduced the earlier hashes. The shared mode 65 also reproduced all scored fields in each overlapping comparison, apart from its baseline-dependent changed-pixel count.

The [64 → 65](wheel4-65-trace.json) and [65 → 66](wheel4-66-trace.json) Wheel ×4 receipts work with the [offline chain check](../../../examples/clip_quality.md#compare-adjacent-runs). [measurements.json](measurements.json) includes full clip hashes, patch locations, per-frame totals, path flags and raw sums. Build the single-file viewer from the repository root with `python3 docs/progress/pack.py --grid Neuron-Patches-66.html` and a fresh destination.
