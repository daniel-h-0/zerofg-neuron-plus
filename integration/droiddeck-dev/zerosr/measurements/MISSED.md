# Spatial output while a response is missing · 26 December 2026

The continuous NPU profile can show the right source while waiting
for its correction and still flicker when corrections come and go.
The development compositor now uses a small fitted edge correction
in the existing display pass on those draws. The GPU network stays
off. The [settling rule](RESIZING.md), source IDs, delay and actual
correction counters stay the same. This applies only to single-frame
NPU scaling with the continuous model.

This is a laptop comparison against the previous plain base. Lower
errors are better. Percentages are averaged over paired cases. A win
requires a strictly lower score. The 720p cameras use true motion,
the recordings use [estimated motion](RECORDINGS.md), and the short
stays use true motion at 1080p.

| Test | Matched replies | Image error | Motion error | Wins on image / motion |
|---|---|---:|---:|---:|
| 96 cameras and input filters | none | −2.52% | −1.53% | 96 / 82 |
| Same | alternating | −1.42% | −4.55% | 96 / 96 |
| Same | seven of eight | −0.40% | −2.01% | 96 / 94 |
| 96 resampled game settings | none | −1.74% | −0.41% | 58 / 54 |
| Same | alternating | −0.92% | −2.51% | 58 / 87 |
| Same | seven of eight | −0.25% | −0.77% | 56 / 88 |
| 56 short stays of one to seven draws | no worker | −1.87% | −1.81% | 56 / 56 |

**Where it loses.** With no replies Skyrim lost 0.34% on image and
0.94% on motion. Ace Combat 7 improved by 3.83% and 1.76%. With
alternating replies Skyrim still lost 0.17% on image and improved
by 0.32% on motion. Each game contributes 48 settings from six clips.
The camera sweep covers 24 trajectories at four input filters.
Repeated takes and render sizes are correlated.

**The GPU default for changing sizes still holds.** In the 24 direct
render cases, alternating replies still cost 6.96% more motion error
than the GPU, down from 9.79%. Deliberately softened inputs still
cost 57.24%. On direct input the same number of replies in two
long gaps cost 0.83%. See [coverage](COVERAGE.md) for the previous
version and how to read the counters. Injected replies do not give
device timing. This pass has no measured Thor cost yet.

## Fit and verification

The [fit](../spatial/missed_fit.py) uses 88,473,600 training pixels.
Seven symmetric terms use the same five bilinear samples and four
texels as the ordinary output clamp. Each comes from the displayed
source. Their target blends 74% of the NPU reference's displayed
change, 12% before clipping and 14% of the reference image minus
the base. The loss also matches differences between paired views,
weighted by 1.25. The fit stores its second moments for verification.

At run time each within-cell slope fades with its phase. The diagonal
fades on both axes. The adjustment fades near unity scale and is
limited to 0.055 before strength, tint and the final clamp. It uses
no knot reads. Pipeline creation is attempted once at spatial NPU
setup. A failure or zero strength preserves the plain base. The
Vulkan host suite covers both cases, wrong-source replies, resizing
and visible changes on edges. Only accepted corrections count as hits.

The [evidence](evidence/temporal/missed-26.json) stores all ten changed
spatial schedules on each camera, both sets of three recording schedules
and all short stays. All 96 fully covered spatial outputs and all
1,056 four-phase runs matched the earlier [reply sweep](evidence/temporal/replies-26.json)
byte for byte at this step. They are stored once there. All 96
fully covered recordings also matched the earlier sweep. Later
display changes should be measured separately. The paired loader
checks the archive digests, camera and clip order, schedule identity,
coverage and fit.

~~~sh
python3 temporal_bench/missed_pairs.py
# With the spatial training environment, original patch banks and checkpoint
python3 spatial/missed_fit.py "$banks" "$checkpoint" --device cuda
~~~
