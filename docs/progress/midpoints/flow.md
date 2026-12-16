# Guided and dense motion at 720p

[Baseline and cadence](README.md) · [Full measurements](flow.csv) · [Existing 32-pixel patch examples](../grid/README.md)

A second estimator reduced average error on camera pans but made the 32-pixel boundaries more pronounced by one measure. The most selective dense variant lowered mean RGB error from **1.8373 to 1.8067** across 144 OpenArena pans. Severe positions fell from 417,513 to 405,791. On the 43 modest-motion pairs using local synthesis, it added **990** severe positions.

These are development experiments on mode 66. No variant below is enabled in the worker. The lab used these same examples to choose variants, so the results need confirmation on separate recordings. The study measured image error on a scalar host. It did not time a second motion pass on Hexagon.

## Where the results differ

Each table compares a proposal with the original mode 66 output on the same inputs. Negative percentages mean less error. **Better / worse** counts whole images. **Severe** counts positions with at least one channel off by 64 or more. **Jumps** measure how sharply the signed reconstruction error changes between adjacent pixels. The last two columns compare the same locations before and after the change.

### Modest motion with local synthesis, 43 pairs

| Variant | Better / worse | RGB error | Severe pixels | Jumps at 32 px | Interior jumps |
|---|---:|---:|---:|---:|---:|
| `guide` | 11 / 32 | +0.82% | +0.48% | +2.74% | +1.84% |
| `guide-mid` | 11 / 32 | +0.87% | +0.65% | +3.37% | +1.78% |
| `guide-agree` | 37 / 6 | -0.25% | -0.24% | -0.69% | -0.87% |
| `guide-near` | 33 / 10 | -0.11% | -0.22% | -1.04% | -0.75% |
| `direct` | 31 / 12 | -0.43% | +0.86% | -0.69% | -1.41% |
| `splat` | 30 / 13 | -0.26% | +1.25% | -0.70% | -1.38% |
| `weighted` | 31 / 12 | -0.33% | +1.20% | -0.73% | -1.43% |
| `selective` | 34 / 9 | -0.59% | +0.40% | -0.12% | -0.93% |

### Camera pans with local synthesis, 133 pairs

| Variant | Better / worse | RGB error | Severe pixels | Jumps at 32 px | Interior jumps |
|---|---:|---:|---:|---:|---:|
| `guide` | 5 / 128 | +3.39% | +8.32% | +6.95% | +4.61% |
| `guide-mid` | 4 / 129 | +3.34% | +8.33% | +7.58% | +4.73% |
| `guide-agree` | 40 / 93 | +0.11% | -0.46% | +0.35% | +0.15% |
| `guide-near` | 25 / 108 | +0.07% | -0.09% | -0.26% | -0.22% |
| `direct` | 84 / 49 | -0.94% | +0.65% | +0.52% | -0.95% |
| `splat` | 85 / 48 | -1.15% | +1.16% | +1.44% | -0.74% |
| `weighted` | 94 / 39 | -1.56% | +0.48% | +1.39% | -1.03% |
| `selective` | 108 / 25 | -1.75% | -2.87% | +1.18% | +0.41% |

The guided filter alone made 128 of 133 pans worse. Requiring agreement reduced the damage but still left 93 worse. Selective dense flow improved 108 pans, yet squared jumps at the 32-pixel boundaries grew 1.18% against 0.41% in the interior. A better mean score alone gives little reason to expect fewer visible squares.

The same problem appears when averaging across motion types. Weighted dense flow removed 8,537 severe positions over all 85 mixed pairs. It added 2,975 on their modest-motion subset. Keep both populations and the grid measurements when evaluating any further change.

## Variants

The reference is mode 66. All proposals change only ordinary local seams. They leave special paths, stroke repair and the final overlay intact. Sampling uses opposite half-displacements rounded to sixteenths of a pixel.

* **Guided motion** fits each component of the displacement to a brightness guide at quarter width and height, smooths the coefficients and evaluates at native resolution. `guide` uses averaged endpoint brightness, radius four and regularization 12². `guide-mid` uses the existing synthesis as its guide. `guide-agree` mixes center and offset-grid estimates, uses regularization 6² and takes half the proposal only if its mismatch is no more than eight levels above the center estimate. `guide-near` limits motion and uses radius two.
* **Dense motion** uses bidirectional OpenCV DIS preset 2 on grayscale endpoints. The lab averaged displacement over 4 × 4 cells. `direct` averages the signed estimates in place. `splat` transports votes halfway and normalizes the four bilinear contributions at their destination. `weighted` scales each vote by `1 / (1 + p²)`, where `p` is summed absolute RGB mismatch divided by 36 plus the round-trip displacement in pixels measured with the L1 norm.
* **Selective dense motion** takes the weighted proposal if its endpoint mismatch beats the best participating original estimate by more than eight levels. It takes half if within two levels above that estimate and otherwise keeps the original. The next test worth isolating is the per-pixel agreement check with existing motion candidates. It might avoid the cost of a second estimator.

## Inputs and measurements

The [CSV](flow.csv) records the experiment at `11bfa4b54889dbe321b20da7e28c64a922488977`. It covers 229 independent midpoint triples at 1280 × 720. Only the two real endpoints enter prediction. The held-out frame supplies the scores. The mixed set uses 69 recording triples and 16 OpenMW triples. The pan set uses the 72 clean and 72 HUD OpenArena triples at 720p. Corresponding HUD and clean cases share camera poses.

The rows overlap. `modest` is a 45-pair subset of `mixed`. Rows ending in `-local` exclude full camera projections, which stayed unchanged. Each of the two main sets has 11 such projections. The `input_sha256` column hashes the sorted, concatenated list of the three lowercase RGBA8 digests per triple in earlier, later, target order, with no separators.

For each neighboring pair horizontally and vertically, subtract the signed errors in R + 2G + B and square the difference. Group by the second pixel's coordinate modulo 32. `grid0` is the boundary, `grid16` the half-tile offset and `interior` all other positions. Percentages compare like positions. Divide by the respective counts of neighboring pairs before comparing absolute values between groups. A severe patch has mean absolute RGB error of at least 16 in an aligned 32 × 32 cell. These measures do not establish how the sequence looks in motion.
