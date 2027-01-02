# Mode 71 midpoint reconstruction

[Algorithm changes](../../algorithm.md#mode-71-scrolling-foregrounds) · [Replay tool](../../../distribution/windows.md) · [Mode 70](../substep/README.md)

**Removed on 2 January 2027.** The current source ends at mode 70. To run mode 71, check out [`2a5b5c4`](https://github.com/daniel-h-0/zerofg-neuron-plus/tree/2a5b5c460c86a871d2de82557eecde1dde7d6aea).

Mode 71 was an opt-in comparison for a **single midpoint**. On scrolling levels, a large part of the background can move by an exact number of pixels. Moving a character by that same amount can erase part of its outline. The second search uses disagreements with the background to find a separate motion. Another check prevents some repeated textures from pulling a 32-pixel patch toward the wrong copy.

## Held-out SuperTux routes

Each route supplied 384 pictures. The estimator saw the endpoints two frames apart, with a hidden original between them. Each run scored 191 midpoints. The columns count pictures whose total absolute RGB error decreased or increased. A severe miss is a pixel with at least one channel off by 64 or more out of 255. Negative changes in the last column mean fewer severe misses.

| Route | Input | Better than 70 | Worse | Change in total RGB error | Change in severe misses |
| --- | ---: | ---: | ---: | ---: | ---: |
| Coils | 720p | 16 | 0 | −0.2850% | −4,489 |
| Roots | 720p | 52 | 2 | −0.2373% | −2,081 |
| Fork | 720p | 78 | 1 | −0.8176% | −4,155 |
| Forest | 1080p | 4 | 3 | −0.0001% | −4 |
| Ice | 1080p | 56 | 0 | −0.3226% | −1,550 |
| Skies | 1080p | 108 | 23 | −1.2067% | −17,511 |
| Fall | 1080p | 6 | 0 | −0.0004% | −9 |

Out of 1,337 midpoints, **320 improved, 29 regressed and 988 tied**. Total RGB error fell 0.4454% and the severe count fell by 29,799 compared with 70. Compared with 69, total error fell 0.3770% and the severe count fell by 98,222. These totals sum errors across pixels. Larger images therefore contribute more.

## Other recordings

In a broader sweep, 5,238 midpoints at 720p and 1,440 at 1080p improved by about 0.0010% and 0.0006% in aggregate versus mode 70. Severe misses **increased** by 4,589 and 769 respectively. All 18,921 images from ×3 and ×4 batches retained zero changed pixels. On 1,584 single-step F1 midpoints, 71 reduced total RGB error by 1.1772% against 69. Almost all of that benefit was already in 70. The additional change from 70 to 71 added 1,751 severe misses.

These are existing desktop research results recovered from the score logs for the imported headers. They do not measure a game running on the Android worker. A development simulator run also showed extra search cost on a gauge scene. The later fast path under investigation remains outside this candidate.

## Reproduction

The private recordings are excluded. The [synthetic regression](https://github.com/daniel-h-0/zerofg-neuron-plus/blob/2a5b5c460c86a871d2de82557eecde1dde7d6aea/bench/resident/adaptive/check_scroll_layer.cpp) covers two moving layers, competing offsets, odd shifts, border masks, rolling source bands and schedules that must bypass the new search. Run `bash check.sh` at the root of a checkout of `2a5b5c4`. For your own material, use [clip_quality.py](../../../examples/clip_quality.md) with `--candidate 71 --gap 2 --trace` to compare with mode 70. Repeat at gaps 3 and 4.
