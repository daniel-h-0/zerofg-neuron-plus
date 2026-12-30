# Crest · Fine detail and repeated gaps · 30 December 2026

**Crest recovers some of the detail lost by [Glide](GLIDE.md) while
reducing both pooled motion errors near 1.5×.** On 96 repeated-gap
clips, it cuts wrong decisions after the first disruption from 430 to
168 and ends out of phase on nine clips, down from 25. Keep this a
replay candidate. Some pans shimmer more, the hardest bursts still lose
lock, and the display network adds unmeasured cost.

See [Focal](FOCAL.md) for the vertical correction, the nine-pan comparison
against Balanced and a separate test of consecutive skips.

The [compiled replay observations](evidence/temporal/recurrent-30/crest.json)
join to the [Glide controls](evidence/temporal/recurrent-30/glide.json)
and [other scales](evidence/temporal/recurrent-30/glide-scales.json)
on matched inputs and targets. All programs ran on Mesa llvmpipe with
20% sharpening. GPU means the continuous shader. Integer means the
portable worker with every reply on time. The missing frames are game
pictures. No NPU reply is dropped. The study covers jittered history,
leaving single-frame models, production shaders, post processing and
shipping defaults unchanged.

## What comes back at 1.5×

On the six original 720p to 1080p trajectories, pool each error in
squared 8-bit luminance units and take the square root. Lower is better.
Adjacent follows the fractional pan by bilinear interpolation. Cycle
compares errors four pictures apart with exact integer registration.
Fine is the error after subtracting each pixel's four-neighbor mean.
Contrast is the component of output detail aligned with target detail,
divided by target energy. One would reproduce the target amplitude.
Extra uncorrelated grain does not earn credit for contrast.

| Footprint | Replay | Image | Adjacent | Cycle | Fine | Contrast |
|---|---|---:|---:|---:|---:|---:|
| Sharp | Lab 13 Full | 3.481 | 3.050 | 2.384 | 3.360 | .325 |
| | Balanced GPU | 3.303 | 2.784 | 2.492 | 3.173 | .429 |
| | Glide GPU | 3.225 | 2.525 | 1.859 | 3.264 | .313 |
| | Crest GPU | 3.187 | 2.468 | 1.793 | 3.222 | .328 |
| | Balanced integer | 3.269 | 2.770 | 2.481 | 3.150 | .446 |
| | Glide integer | 3.190 | 2.510 | 1.849 | 3.236 | .324 |
| | Crest integer | 3.141 | 2.448 | 1.784 | 3.180 | .345 |
| Averaged | Lab 13 Full | 3.287 | 2.728 | .989 | 3.489 | .221 |
| | Balanced GPU | 2.929 | 2.309 | 1.079 | 3.273 | .280 |
| | Glide GPU | 2.953 | 2.299 | .947 | 3.332 | .265 |
| | Crest GPU | 2.932 | 2.279 | .886 | 3.297 | .272 |
| | Balanced integer | 2.886 | 2.298 | 1.093 | 3.232 | .295 |
| | Glide integer | 2.910 | 2.286 | .947 | 3.294 | .279 |
| | Crest integer | 2.871 | 2.258 | .891 | 3.238 | .293 |

This recovers about 46% / 65% of the sharp fine-error gap to Balanced
(GPU / integer) and 59% / 90% of the averaged gap. The gain in actual
contrast is smaller, particularly on sharp samples. On sharp input,
adjacent error improves over Glide on all six pans on both paths.
Cycle improves on four of six, with a worst regression of 1.78%.
On averaged input the largest image regression is 1.16%. Excluding
the entire diagonal where Full sometimes misread the phase, Crest
still reduces adjacent error against Full by 10.15% / 10.99% on sharp
and 2.96% / 3.93% on averaged inputs.

### Other trajectories

Use the remaining sheets 6–8 at (+0.75, −0.25), (−1.25, 0) and
(0, +0.5) output pixels per picture. All five programs identified
every phase correctly here. Sharp motion on the GPU route is effectively
tied with Glide. These three harder sheets still improve on pooled fine
error, contrast and image error on both routes.

| Footprint | Replay | Image | Adjacent | Cycle | Fine | Contrast |
|---|---|---:|---:|---:|---:|---:|
| Sharp | Lab 13 Full | 7.729 | 6.178 | 7.067 | 7.236 | .416 |
| | Glide GPU | 7.534 | 5.867 | 6.597 | 7.086 | .420 |
| | Crest GPU | 7.424 | 5.865 | 6.595 | 6.991 | .443 |
| | Glide integer | 7.508 | 5.829 | 6.517 | 7.068 | .421 |
| | Crest integer | 7.385 | 5.819 | 6.506 | 6.959 | .444 |
| Averaged | Lab 13 Full | 7.264 | 4.956 | 2.879 | 7.555 | .313 |
| | Glide GPU | 6.977 | 4.867 | 2.829 | 7.344 | .342 |
| | Crest GPU | 6.913 | 4.824 | 2.755 | 7.272 | .353 |
| | Glide integer | 6.902 | 4.846 | 2.829 | 7.277 | .351 |
| | Crest integer | 6.813 | 4.796 | 2.766 | 7.177 | .367 |

On the sharp vertical half-pixel pan, GPU cycle error rises from
4.113 to 4.330 while fine error falls from 7.182 to 6.986. On the
sharp horizontal −1.25 pan, Full wins cycle error at 5.109 against
Glide GPU's 5.838 and Crest GPU's 5.875. A stronger detail gain across
the whole frame risks magnifying these failures.

Across all nine trajectories, relative to Glide, sharp fine error falls
1.32% / 1.60%, adjacent 0.62% / 0.79% and cycle 0.51% / 0.63%.
On averaged input the corresponding reductions are 1.00% / 1.46%,
0.88% / 1.08% and 3.28% / 2.91%.

Each trajectory uses a different mosaic of 192 validation patches.
Content and speed are confounded. The first six informed model
selection. The last three were scored after freezing Crest. The sheets
also appear in earlier work with other motion. These are controlled
translations, with no camera turns, occlusions or HUD. Sintel © Blender
Foundation, www.sintel.org, CC BY 3.0.

## Nearby ratios

Repeat the [small fractional sweep](GLIDE.md#fractional-motion-at-other-scales).
These are percentage changes in pooled **image / adjacent / cycle** RMS
against Glide on the same 12 clips at each width. Output is 384×288.

| Scale | Input width | GPU | Integer |
|---|---:|---:|---:|
| 1.412× | 272 | −1.54 / −3.74 / −3.83 | −1.32 / −3.58 / −3.79 |
| 1.477× | 260 | −1.65 / −1.64 / −4.33 | −1.50 / −1.50 / −4.01 |
| 1.500× | 256 | −1.77 / −1.15 / −5.12 | −1.74 / −0.92 / −4.99 |
| 1.524× | 252 | −1.63 / −1.34 / −2.45 | −1.57 / −1.12 / −2.14 |
| 1.600× | 240 | −0.95 / −2.19 / −3.99 | −1.13 / −2.01 / −3.68 |

All 24 center comparisons preserve the complete stored history byte
for byte. The 1.2×, 1.333×, 2× and 3× checks preserve all 96 output
streams byte for byte. All 216 phase streams match. This establishes
scope on ordinary motion. The new recovery logic is active at other
ratios too when pictures go missing.

## Bursts, catch-up and delayed queues

Submit continuous labels and vary both the delivered projection and the
scene position. Each 32-picture clip starts the disruption at index 22,
23 or 24. A correct decision tracks the cumulative difference between
picture and label modulo four. Count every mistake from the first
disruption through the end, including later disruptions. Clean means
all those decisions are correct. First is RMS on the first affected
picture. Recovery averages the per-clip mean squared errors over the
whole remaining interval before taking the root. Use 40×40 interiors,
the integer route and 256×192 to 384×288.

| Set | Replay | Wrong | Clean / 48 | First | Recovery |
|---|---|---:|---:|---:|---:|
| Pilot | Lab 13 Full | 303 / 444 | 0 | 4.631 | 4.776 |
| | Glide | 221 / 444 | 1 | 3.806 | 4.227 |
| | Crest | 71 / 444 | 31 | 3.192 | 3.182 |
| Additional | Lab 13 Full | 288 / 432 | 0 | 4.389 | 4.337 |
| | Glide | 209 / 432 | 6 | 3.495 | 3.875 |
| | Crest | 97 / 432 | 25 | 3.488 | 3.181 |

The second set uses 48 disjoint training-split mosaics, different pans
and shifted event starts after freezing the candidate. It gains little
on the very first picture. Most of its improvement comes later.
Before disruption, Full made 13 / 33 errors and both Glide and Crest
made 10 / 15. The six schedules each have eight clips per set.

| Schedule | Pilot errors, Glide → Crest | Additional errors, Glide → Crest |
|---|---:|---:|
| Three holds, catch up, another hold and release | 38 → 5 | 35 → 1 |
| Three separated single skips | 35 → 20 | 37 → 15 |
| Back-to-back skips followed by a double and a single | 40 → 7 | 43 → 37 |
| Triple skip followed by a single and a double | 47 → 23 | 49 → 29 |
| Two holds, delayed catch-up, another hold and release | 32 → 9 | 37 → 7 |
| Three holds with the queue left behind | 29 → 7 | 8 → 8 |

On the additional rapid and long schedules, just one clip in eight
stays correct throughout each. The rapid case still has higher recovery
RMS than Full (4.212 versus 4.154). A wrong first jump can leave the
velocity estimate out of step with subsequent pictures.

On the original six burst clips the tracker goes from 19 wrong
decisions in 150 to zero. Normal, hold, catch-up, queue and skip totals
stay at 0, 3, 0, 0 and 2. The separate 32 isolated skips, 16 additional
skips and 16 stops retain Glide's exact mistake locations (12, 10 and
zero errors after onset). First-picture RMS changes from 3.187 to 3.169,
3.655 to 3.656 and 2.347 to 2.336.

## How Crest works

Glide's history can lose its last reliable vote after a repeat. Use
the existing luma comparison to continue an established repeat streak
for up to four holds. Store the streak and pre-gap velocity in the
spare channels of Glide's ninth phase texel. For a few arrivals after
a correction, compare one to four intervals of predicted travel with
the observed flow, accounting for each possible jitter and the flow
search limit. A repeated picture alone does not imply a later catch-up.
The tracker has no access to the synthetic offsets.

The display correction follows Glide's history write. A 16-input,
12-ReLU, 16-output network predicts gains on signed luminance differences
from Glide's existing taps, including directional curvature, spatial
residual and the cubic reconstruction. No extra history samples are
needed. The activated branch adds 384 dense multiply-adds per pixel
plus features and a final dot product. It fades with Glide's motion,
area and history confidence. The correction is zero for ranges at or
below three luma codes, reaches full strength at 15 and is limited to
11 codes before attenuation. Flat-field protection does not establish
a perceptual noise win in games.

Fit from actual Glide shader traces. Use 80 small training mosaics and
14 large mosaics, mixing the two routes and 12 moving frames after 20
still frames. Sample 16×16 regions. Draw four small and six large tile
sequences per batch. CPU AdamW used seed 80535, 2,400 updates, cosine
decay from .006 to .0003 and gradient norm limit 2. Combine squared
image, adjacent, cycle and fine errors with weights 1, 1.25, 3.1 and
1.55, subtract 1.18 times the fine residual's correlation with the
target, and divide by (target fine energy + 4) raised to .39.

Refit only the linear output layer using second moments on five training
groups (small, large sharp and averaged, and two texture-heavy groups).
Penalize changes from the learned weights. Impose separate bounds on
adjacent and cycle error, including groups of clips that had regressed
on a first fit. One earlier candidate reduced sharp fine error by 2.06%
but raised small 1.5× adjacent error 0.84% on the integer path. The
tables use the final compiled shader with rounding and limits active.
The full checkout pins the network and shader hashes in
`temporal_bench/recurrent_crest.json`.

## Recheck

Use the [Glide instructions](GLIDE.md#recheck) for the NDK, reference
programs and software Vulkan driver. From the ZeroSR tree
in the full checkout, use fresh destinations.

```sh
python3 temporal_bench/crest_results.py
python3 temporal_bench/recurrent_crest.py "$out" --tools "$ndk/shader-tools/linux-x86_64"
LIVE_REPLAY=0 ZERO_POST_MOTION=0 ZERO_REPLAY_CACHED=0 sh "$out/temporal_bench/build_chain.sh" "$cpp" "$exe"
python3 temporal_bench/recurrent_subpixel.py "$bank" "$worker" "$exe" "$row" --route worker --sheet 6
python3 temporal_bench/recurrent_burst.py "$bank" "$worker" "$full" "$glide" "$exe" "$clip" --index 3 --extra
```

Use sheets 0–8 with and without `--covered`, on `gpu` and `worker`.
Use burst clips 0–47 with and without `--extra`. The clean build
reproduced the measured executable and the extra burst clip above
including all three complete output hashes, votes and errors.
