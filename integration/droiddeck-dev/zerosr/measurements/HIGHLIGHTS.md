# ZeroSR reflections, motion and overlays · 27 December 2026

[R6](EXTINCTION.md) keeps the reflection improvement and recovers
most of the lost HUD accuracy. This page records the R5 experiment.

## R5 is a comparison build

Keep the [R3 display](PLACEMENT.md), its [lighting correction](PLACEMENT.md#keeping-real-light-changes)
and the [sparse-scene phase vote](PHASE.md) as controls. R5 stops a
reflection from jumping on a second Ace Combat canopy. It also
damages small HUD strokes on a resampled approach. That rules out
promoting R5 as the general four-phase filter. Single-frame rendering
and the two spatial networks stay unchanged.

These are **laptop Vulkan** measurements. NPU means the integer reference
with a matching correction for every input. The recordings contain no
on-device deadline misses, driver timing or power measurements.

### Original game pictures

All eight frames use exactly the same camera samples for every route.
The first report compared Full single with the initial NPU history
path. The sky report used history on both sides. The table uses
**jitter on both sides**. Grid and fine variation are local RMS
brightness levels, as defined in [the placement study](PLACEMENT.md#reported-pictures).
The change rows use seven successive differences at fixed coordinates.
A lower value can result from blur or genuine motion suppression.
There is no native 1080p truth for these pictures.

| Check and input | Full | First NPU | R3 NPU | R5 NPU | R5 GPU |
|---|---:|---:|---:|---:|---:|
| W1 canopy grid at 1.5× | 0.503 | 1.402 | 0.063 | 0.063 | 0.062 |
| J P1 sky fine variation at 1.5× | 0.691 | 1.160 | 0.596 | 0.597 | 0.593 |
| J P1 sky change at 1.5× | 1.082 | 2.052 | 1.102 | 1.113 | 1.110 |
| I K1 highlight change at 1.5× | 0.894 | 0.741 | 4.472 | 0.552 | 0.602 |
| I K1 highlight change at 1.69× | 3.429 | 6.210 | 6.665 | 0.293 | 0.293 |
| I K1 highlight change at 2× | 0.852 | 0.375 | 2.438 | 0.266 | 0.267 |

The highlight rows recheck the largest R3 losses from the wider
[neighbourhood survey](PLACEMENT.md#where-full-still-looks-better).
Each location is a 12 × 12 patch at x = 948, with y = 708, 744 or
768 respectively. The pooled check covers all 21 recordings. The
wider selection has 16, 28 and 56 phase-sensitive tiles. With those
same tiles the NPU brightness change moves from 1.520 to 0.540,
1.751 to 1.028 and 1.099 to 0.670. The samples are correlated.

At 1.5×, 297 of 74,415 quiet tiles still have more than 0.1 extra
levels of fine variation relative to Full. Two exceed R3 by that
margin. None of the 15,204 flat tiles do. The K2 point at (864, 756)
illustrates the distinction between preserving a real small source
feature and hanging on to it after it has faded. Step through that
point in the private comparison (local captures only).

### What failed

Each row below averages 96 relative differences, 12 recordings
resampled to eight input sizes and displayed at 1280 × 720. Negative
image or motion error is better. Motion uses the same accepted
reference correspondences on both sides. The final column counts
lower image error. The single comparison uses centred input pictures
and the jitter comparison uses registered projections. Full uses
the Lab 13 path for the corresponding mode and size.

| Trial vs Full | Image | Motion | Wins |
|---|---:|---:|---:|
| R3 GPU single | −1.49% | +0.54% | 72/96 |
| R3 NPU single | −1.43% | +0.83% | 73/96 |
| R5 GPU jitter | −7.21% | −3.04% | 95/96 |
| R5 NPU jitter | −7.07% | −3.10% | 95/96 |

R5 beats its own centred single-frame path on image error in just
42 of 96 pairs per route. The [specialist test](PANEL.md) separately
preserves the exact panel geometry for the old 1.5× and 2× models.
On those 24 windows, free-running R5 keeps the prior phase decisions
and the largest motion error increase is 0.012%. The broader size
sweep catches a failure these two ratios miss.

Relative to R3, R5 GPU jitter averages +0.114% image error and
+0.197% motion error. The **1278 × 718 approach** alone gives +3.48%
and +3.87%. The NPU gives +3.48% and +3.84%. At 1280 × 547 the same
recording loses to Full on image error. The extra error concentrates
on the clock, score, radio border and flight instruments.

Here are the image RMS levels inside eight fixed rectangles on that
approach. These rectangles include background. They were selected
after inspecting the residual and are regression checks. All elements,
including the HUD, were resampled at the registered camera offset.
Use the separate synthetic HUD test for genuinely fixed UI.

| Input | Full single | R3 NPU single | Full jitter | R3 NPU jitter | R5 NPU jitter |
|---|---:|---:|---:|---:|---:|
| 1278 × 718 | 2.168 | 2.080 | 4.482 | 4.829 | 5.036 |
| 853 × 480 | 5.641 | 5.509 | 5.902 | 5.732 | 5.821 |
| 640 × 360 | 7.968 | 8.174 | 7.610 | 7.051 | 7.018 |

At the smallest enlargement, R5 NPU also raises the error on successive
differences in those regions from 7.522 to 7.880. Outside them image
error moves from 1.240 to 1.248. Each split recombines in squared
units to match the archived whole image, including the predecessor
for the first difference.

### How the trial works

Starting from `ef329ec2`, the half-size accumulator compares the
observed green shift with the effect of jitter on a linear ramp.
The mean of the two 2 × 2 cells estimates that ramp. A large residual
that repeats four draws apart contributes to the existing repeat
counter. This adds no texture reads or passes. The extra cue runs
inside the same learned, phase-valid branch as the lighting check.
The last three components of phase texel five hold doubt, stationary
tile fraction and signed exact-repeat share.

```glsl
mediump vec4 gpair = green - .5 * between;
mediump vec2 grad = .5 * vec2(dot(gpair, vec4(-1., 1., -1., 1.)),
                             dot(gpair, vec4(-1., -1., 1., 1.)));
mediump float glint = abs(dot(between, vec4(.25)) + dot(grad, move - moved));
repeated = repeated || phaseLight || (colour < .012 && d < .006 && now > .020 &&
    state.z > .25 && state.y > .06 && !alone && glint > 2. * d);
```

Without the last line's global safeguards, one exact 1.5× panel window
gets 3.42% worse on motion error. The safeguards protect those windows,
but the HUD problem above remains. A strong edge can generate a large
residual even when projection-dependent lighting is absent.

On 20 generated movies with known truth, the 6-level false highlight
falls from 1.233 to 0.743 GPU image RMS and from 1.891 to 0.928 on
successive differences. Across all slow pans, edges, wires and patterns
the largest increase in either error is under 0.01 levels.
A real 3.96-draw pulse is still harmed, from 6.640 to 6.661 versus
6.563 on Full. A real signal exactly locked to the projection cycle
can be ambiguous. These are development checks, including the last
two seeds used while testing the preceding variant.

### Verification

[Highlight data](evidence/temporal/highlights-27.json) binds the input
and output comparisons to the R3 archive. Every one of the 558 outputs
contributes to a digest, including unchanged runs. The
[overlay split](evidence/temporal/overlay-27.json) additionally binds
its 24 replays to the full output digests. The phase reader restores
all 2,582 sequences. Two decisions change, both corrections on
`forest_p120` frames 35–36 under delayed delivery. The remaining
2,258 incorrect decisions out of 93,207 after the test events include
deliberate skips and label faults. This fraction does not estimate
a failure rate in normal play.

The embedded shaders and test vertex validated, the host rebuild
matched byte for byte, the arm64 library export check passed and the
host effects tests passed with Vulkan validation. The direct R8 run
needed a retry after a host timeout.

From `integration/droiddeck-dev/zerosr` with NumPy installed, run

```bash
export PYTHONPATH="$PWD/spatial:$PWD/temporal_bench"
archive=measurements/evidence/temporal
python3 temporal_bench/highlight_pairs.py "$archive/highlights-27.json"
python3 temporal_bench/phase_trace.py "$archive/highlights-27.json"
python3 temporal_bench/hud_regions.py "$archive/overlay-27.json" --region overlay
python3 temporal_bench/hud_regions.py "$archive/overlay-27.json" --region other
```

The reader for the original frames is `temporal_bench/surface_follow.py`.
It needs the private raw bursts and lossless replay tree, including
the candidate routes. The inputs and masks are verified before the
new results are pooled. No game pixels are in either archive.
