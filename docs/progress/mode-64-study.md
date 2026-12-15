# Mode 64 projection and HUD tests

[OpenMW examples](README.md#mode-64-on-openmw) · [Camera scores](camera-64.csv) · [Grid measurements](grid-64.csv) · [Previous study](mode-63-study.md)

Mode 63 could estimate a turn accurately and still draw visible squares. Its fast projection used a common fractional shift within a strip. At wide angles, the right side of one strip and the left side of the next could sample noticeably different parts of the source.

[Mode 64](../../bench/resident/adaptive/project.h) adjusts the fractional weights along the strip. It reuses the same four integer sample neighborhoods, so the correction still has a limit. The [fixed overlay test](../../bench/resident/adaptive/fixed.h) also accepts short recurring edges when stronger evidence confirms the HUD elsewhere.

Unless indicated, these are comparisons of the complete scalar workers in [the gallery build](https://github.com/daniel-h-0/zerofg-neuron-plus/tree/mode-64-gallery/bench/resident/adaptive). The worker source matches research revision `7ba9e61e`. The camera study used scoring revision `95e2edc7` and report `0605a385`. The separate HUD test below holds the camera fixed to distinguish the effects of sampling and masking.

## OpenArena camera paths

The scalar producer saw two real endpoints. OpenArena rendered the hidden times separately in software Vulkan. No camera poses, hidden frames or overlay labels went to the producer. The [per-suite table](camera-64.csv) contains source manifest and score digests. We matched the 12 earlier suites against the mode 63 inputs and scores, then included four more lens sweeps with the HUD on and off. These are controlled paths in one engine. Paired views share scene content.

| Multiplier | Pairs | Hidden images | RGB MAE 63 → 64 | Improved | Worse | Fewer severe pixels |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| ×2 | 384 | 384 | 5.362 → 5.247 | 166 | 2 | 358,234 |
| ×3 | 384 | 768 | 5.859 → 5.747 | 344 | 2 | 752,852 |
| ×4 | 348 | 1,044 | 5.678 → 5.559 | 462 | 0 | 1,088,979 |
| All | 1,116 | 2,196 | 5.686 → 5.570 | 972 | 4 | 2,200,065 |

Each image contributes equally to mean absolute RGB error on a 0–255 scale. A severe error is a pixel with at least one channel off by 64 or more. Raw pixel counts give more weight to 1080p images. The largest increase in mean error was 0.077. The four increases came from two HUD views at both heights. An unchanged mean alone cannot prove that the images are identical.

## Tile and strip boundaries

For each pixel we took the signed difference from the hidden image in (R + 2G + B)/4. We squared the change in that difference from its left and top neighbors. A horizontal comparison contributes to the bin for its later x coordinate modulo 32, and a vertical one uses y. We normalized each bin by its own number of comparisons before averaging images. The [32-phase table](grid-64.csv) includes all bins. The numbers below are squared levels.

| Horizontal FOV, fixed origin | Images | Grid 63 → 64 | Interior 63 → 64 | Grid above its immediate neighbors 63 → 64 |
| --- | ---: | ---: | ---: | ---: |
| Below 90° | 500 | 53.26 → 48.55 | 41.71 → 40.36 | 10.08 → 6.95 |
| 90° through 125° | 266 | 48.36 → 42.23 | 33.54 → 31.65 | 13.72 → 9.66 |
| Above 125° to below 155° | 368 | 49.85 → 37.83 | 31.72 → 27.26 | 18.04 → 10.20 |
| 155° or more | 486 | 78.59 → 58.85 | 39.96 → 33.65 | 40.24 → 24.74 |
| All images including other motion | 2,196 | 58.85 → 50.46 | 40.43 → 37.70 | 17.50 → 11.39 |

![Grid and strip boundary errors at 155 degrees or wider](../figures/grid-64.svg)

Grid means phase 0. Interior pools the other 31 phases. The last column subtracts the mean of phases 31 and 1 to distinguish a boundary spike from a broader change in sharpness. In the widest group, the phase 8, 16 and 24 scores also fell, from 71.41, 78.45 and 70.81 to 54.70, 59.40 and 53.66. The residual pattern suggests that strip sampling still matters. A grid score cannot identify the cause of every individual block in a different game.

On the original 1,620 images the phase 0 value is now 51.34. The same statistic went from 57.27 in mode 62 to 60.37 in mode 63. RGB error on that set went from 6.742 to 5.414 to 5.293.

## HUD restoration

In a separate diagnostic we rendered the same poses with and without the HUD and used their difference only for scoring. We kept 307 images projected by mode 63 from `panel`, `panelhd` and `hud`. The old camera was held fixed while testing the strip and mask changes. The resulting total absolute error matched the complete mode 64 replay on every one of these images. Each row pools pixels across both heights.

| Hidden HUD difference, max RGB channel | Pixels | MAE 63 → 64 |
| --- | ---: | ---: |
| Less than 4 | 375,768,195 | 2.769 → 2.571 |
| 4 through 15 | 1,971,001 | 6.159 → 5.877 |
| At least 16, real endpoints differ by less than 16 | 17,950,945 | 3.148 → 1.924 |
| 16 through 63, endpoints also differ by at least 16 | 1,184,688 | 23.159 → 19.498 |
| At least 64, endpoints also differ by at least 16 | 1,256,371 | 38.723 → 33.007 |

The strip correction alone removed 83,203 severe errors here. The combined strip, mask and restoration changes removed 883,933. Disabling the mask when choosing which projected source to trust, while still restoring fixed detail afterwards, instead added 734,492 versus 63. Recognizing a stationary icon at its own position is only half the problem. The camera can also copy that icon to a second position.

## Limits and verification

Both modes reported 42 reset decisions and 643 measured fixed-origin camera guides. Five guides had a 95th-percentile displacement error over four pixels. The cases were `arc` pairs 49 and 56 and `archd` pairs 3, 17 and 45, at 100°, 60°, 80°, 170° and 35° respectively. The worst was 40.68 px at 170°. Only three of the five used whole-frame projection. A shared camera guide can also reach the upscaler when frame synthesis uses local motion. The [independent 720p replay](../../bench/resident/adaptive/stack/README.md) checks that handoff, including a small last-frame regression.

The research build passed the 720p and 1080p Hexagon v73 simulator fixtures and compiled for Android and Hexagon. The CPU measurements above do not establish hardware cost, presentation pacing or driver behavior.

## Test inputs

The [camera replay method](../validation.md#controlled-camera-replay) covers fixed origins, translations and zooms. The score digest identifies the paired run file. It changes between studies because the comparison modes changed. The input digests and mode 63 errors match across the original twelve suites. The per-suite CSV uses gap 0 for pooled scores. Gaps 2, 3 and 4 report the same observations separately. The phase CSV includes all 32 bins per group. The private game harness, raw assets and withheld frames are excluded. For a check with a local input, use the [OpenMW replay commands](README.md#replay-procedure).
