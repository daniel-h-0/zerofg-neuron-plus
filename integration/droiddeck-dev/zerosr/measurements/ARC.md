# Arc · Moving detail and skipped projections · 30 December 2026

[Beam](BEAM.md) follows up on contrast, register use and recovery from
repeated disruptions.

**Arc recovers 31% of the GPU contrast gap and 30% of the integer gap
between [Prism](PRISM.md) and Balanced on the original six sharp pans.**
All four pooled errors fall. On the full nine pans it recovers about
13% of that gap. Balanced still has higher contrast.

These are opt-in software Vulkan replays with four-phase jitter and 20%
sharpening. GPU uses the continuous shader. Integer uses the portable
quantized worker with on-time replies. Neither route measures device cost,
power, precision or late replies. The single-frame networks, Android
profiles and releases are unchanged.

## The original six pans

At 1.5× each 720p mosaic becomes a 1080p image. Each trajectory tracks
192 different Sintel patches for twelve moving frames. The first four
columns measure RMS error in 8-bit luma codes. Lower is better. Adjacent
registers successive residuals by interpolation. Cycle compares errors
four frames apart at the same subpixel position. Fine measures high-pass
error. Contrast projects the output high-pass signal onto target detail.
One means the target amplitude. See [Glide](GLIDE.md) for the method.
Sintel © Blender Foundation, www.sintel.org, CC BY 3.0.

| Sharp input | Image | Adjacent | Cycle | Fine | Contrast |
|---|---:|---:|---:|---:|---:|
| Lab 13 Full | 3.481 | 3.050 | 2.384 | 3.360 | .3253 |
| Balanced GPU | 3.303 | 2.784 | 2.492 | 3.173 | .4289 |
| Lift GPU | 3.157 | 2.455 | 1.766 | 3.204 | .3470 |
| Prism GPU | 3.152 | 2.454 | 1.750 | 3.189 | .3400 |
| Arc GPU | 3.044 | 2.346 | 1.692 | 3.073 | .3677 |
| Balanced integer | 3.270 | 2.770 | 2.481 | 3.150 | .4460 |
| Lift integer | 3.113 | 2.435 | 1.759 | 3.165 | .3644 |
| Prism integer | 3.106 | 2.432 | 1.739 | 3.149 | .3563 |
| Arc integer | 2.999 | 2.324 | 1.681 | 3.033 | .3834 |

The recovered fraction is (Arc − Prism) / (Balanced − Prism) in
unrounded contrast. Against Prism, adjacent error drops 4.40% on GPU
and 4.46% on integer. Cycle drops 3.35% and 3.33%. The fast diagonal
(+1.25, −0.5) gains contrast and stability on both routes. Cycle still
rises slightly on the horizontal half-pixel pan, by 0.30% and 0.36%.

## All nine pans

| Sharp input | Image | Adjacent | Cycle | Fine | Contrast |
|---|---:|---:|---:|---:|---:|
| Lab 13 Full | 5.290 | 4.350 | 4.521 | 4.998 | .3925 |
| Balanced GPU | 5.179 | 4.451 | 5.135 | 4.800 | .4789 |
| Prism GPU | 4.905 | 3.845 | 3.731 | 4.757 | .4311 |
| Arc GPU | 4.829 | 3.773 | 3.705 | 4.673 | .4373 |
| Balanced integer | 5.142 | 4.414 | 5.080 | 4.777 | .4845 |
| Prism integer | 4.869 | 3.815 | 3.683 | 4.725 | .4366 |
| Arc integer | 4.793 | 3.743 | 3.657 | 4.641 | .4427 |

The vertical half-pixel pan improves on all five measures. Cycle falls
3.979 → 3.964 on GPU and 3.935 → 3.921 on integer. Contrast rises
.4409 → .4500 and .4420 → .4513 respectively. On the slower diagonal
(+0.75, −0.25), Arc gives up .0121 of Prism’s GPU contrast and .0122
on integer. On the −1.25 horizontal pan, cycle error rises
0.16% GPU and 0.20% integer.
These pans informed model selection. Each velocity uses different content.

### Averaged input

| Nine pans | Image | Adjacent | Cycle | Fine | Contrast |
|---|---:|---:|---:|---:|---:|
| Lift GPU | 4.624 | 3.320 | 1.574 | 4.982 | .3288 |
| Prism GPU | 4.563 | 3.316 | 1.585 | 4.924 | .3409 |
| Arc GPU | 4.509 | 3.272 | 1.554 | 4.868 | .3439 |
| Lift integer | 4.559 | 3.301 | 1.580 | 4.921 | .3419 |
| Prism integer | 4.504 | 3.298 | 1.592 | 4.869 | .3526 |
| Arc integer | 4.453 | 3.255 | 1.557 | 4.817 | .3546 |

All four errors fall on each averaged pan against Prism. Pooled cycle
error drops 1.99% GPU and 2.19% integer, enough to reverse Prism’s
regression against Lift. Lift still has lower cycle error on some
individual pans, including −1.25 horizontal on integer.

### Smaller patches and other scales

Each row pools twelve clips at 384 × 288 output. The first three
numbers are percent changes in RMS error from Prism. The last column
compares with [Focal](FOCAL.md). Negative is better.

| Width | Route | Image | Adjacent | Cycle | Cycle vs Focal |
|---|---|---:|---:|---:|---:|
| 252 | GPU | −3.32 | −2.12 | −.68 | −1.76 |
| 256 | GPU | −3.82 | −2.95 | −.44 | −1.04 |
| 260 | GPU | −3.31 | −2.22 | −.95 | −.84 |
| 252 | Integer | −3.23 | −2.06 | −.78 | −1.92 |
| 256 | Integer | −3.74 | −2.84 | −.54 | −.93 |
| 260 | Integer | −3.32 | −2.10 | −1.13 | −.89 |

The phase streams match Prism on all 108 clips per route. At widths
128, 192, 240, 272, 288 and 320 all 144 displays and stored histories
match byte for byte. The 36 order tests retain Prism’s error locations.

A separate 24 clips check six velocities in both directions on other
patches. Each direction uses different content. Both footprints reduce
all four pooled errors on both routes. Sharp contrast rises .5356 →
.5529 GPU and .5705 → .5854 integer. Averaged contrast slips .4339 →
.4332 GPU and .4591 → .4569 integer despite the gain on large pans.

## Skip or camera acceleration

Doubling the camera step can look like a missed projection. Arc compares
the measured displacement to twice the previous velocity, once keeping
the submitted phase and once advancing jitter too. When the first
explanation wins clearly it can suppress a false jump. When one and
two skips fit almost equally well, a one-step fit within 25% of the best error can
override a two-phase vote. This operates on trusted motion before a
recovery sequence starts. The **Surge** control uses this rule with
Focal reconstruction. **Revised** uses Prism’s rule on the same base.

The table compares complete models on the integer route. Wrong counts
frames from the event onward, including the first surviving frame.
RMS weights each clip equally. The rows below stay separate from
the older 224 disruptions.

| Controls | Clips | Prism wrong | Arc wrong | Prism RMS | Arc RMS |
|---|---:|---:|---:|---:|---:|
| Pulse · skip | 20 | 11 | 1 | 2.308 | 2.065 |
| Pulse · accelerate | 20 | 20 | 4 | 2.820 | 2.420 |
| Surge · skip | 24 | 9 | 9 | 2.856 | 2.892 |
| Surge · accelerate | 24 | 19 | 12 | 3.247 | 2.966 |
| Transfer · skip | 24 | 13 | 13 | 2.745 | 2.750 |
| Transfer · accelerate | 24 | 12 | 9 | 2.639 | 2.538 |

- **Pulse** informed the rule. Clip 11 previously missed frames 24–31.
  It now recovers immediately. Clip 1 still misses frame 25. Acceleration
  and skip clips use different patches in this set.
- **Surge** pairs the same twelve patches and camera path, changing only
  the projection sequence. The first rule confused a real skip with
  acceleration. This set informed the tighter guard. Clip 45 now avoids
  a seven-frame false correction.
- **Transfer** uses 24 more pairs after freezing both executables.
  It reverses velocity, shifts the event by one phase and uses new
  patches. Only the complete models ran here. Arc prevents one
  three-frame false correction. The isolated-skip decisions tie and
  recovery RMS rises slightly. The large Pulse gain does not generalize
  to this set.

**Bursts and stalls remain open.** Across the earlier 224 clips, the
two phase-only controls give identical pictures. Arc and Prism have
the same 255 wrong phases after disruption, 151 clean recoveries and
15 clips ending wrong. Split bursts still miss 32 frames and stalls
six. First surviving frame error improves 3.016 → 3.008 but RMS over
recovery rises 2.881 → 2.888. Stall RMS increases 2.548 → 2.568.
For recovery alone, Surge with Focal reconstruction gets 2.861 RMS
on this set and retains the new acceleration guard.

## Mechanism and cost

Arc retains more registered history as horizontal speed increases.
The continuous weight fades in from .50 to .82 pixels per frame and
requires local contrast, reliable flow and the existing scale and
motion gates. Applying it equally on both axes made the vertical
half-pixel case worse in a pilot.

The new display network compares tight and linear luma samples from
the current picture and three registered prior projections. It tapers
observations inconsistent with local contrast. A rank-four bilinear
form combines 24 detail features with 12 context features. The final
correction is bounded to eleven luma codes before gating. Only the
history update recurs. The additional display correction stays out of
the stored estimate. No new image bindings are required.

The fit used 18 large and 72 small Prism training traces. The large
sheets reuse the strongest 768 of 2,520 training tiles in four groups.
The small sheets use twelve other tiles each. A regularized least-squares
solution with SVD initialization and L-BFGS refinement balanced image,
adjacent, cycle and fine errors against target-aligned contrast.
The repository includes frozen factors and measurements.

**Compiler warning.** Arc adds seven texture reads. A local Mesa
25.0.0-devel Turnip build with an emulated Adreno 740 identity reported
3,881 → 4,361 instructions and 24 → 48 registers on the accumulation
fragment, reducing maximum waves per core from four to two. The display
variant also dropped from four to two waves. Neither showed private
loads or stores. These are static compiler statistics from
`VK_KHR_pipeline_executable_properties` for the two pinned builds.
A reduced-precision experiment restored four waves but has no quality
qualification. Measure mobile performance and precision before considering
a profile change.

## Reproduce

The [observations](evidence/temporal/recurrent-30/arc.json) join Prism
by input digests. The auditor verifies source and executable pins, input
pairs, targets, phase schedules, scores and patch separation. Use Python
3.11+ with NumPy from the integration’s ZeroSR directory. Review archives
omit build tools and trial factors. For a rebuild use [Focal’s setup](FOCAL.md#replay)
and the Prism and Revised executables from [Prism](PRISM.md#reproduce).

```sh
python3 temporal_bench/arc_results.py
python3 temporal_bench/recurrent_arc.py "$out" --tools "$ndk/shader-tools/linux-x86_64"
python3 temporal_bench/recurrent_arc.py "$ctrl" --phase-only --tools "$ndk/shader-tools/linux-x86_64"
LIVE_REPLAY=0 ZERO_POST_MOTION=0 ZERO_REPLAY_CACHED=0 sh "$out/temporal_bench/build_chain.sh" "$cpp" "$arc"
LIVE_REPLAY=0 ZERO_POST_MOTION=0 ZERO_REPLAY_CACHED=0 sh "$ctrl/temporal_bench/build_chain.sh" "$cpp" "$surge"
python3 temporal_bench/recurrent_subpixel.py "$bank" "$worker" "$arc" "$row" --route worker --sheet 4
python3 temporal_bench/recurrent_surge.py "$bank" "$worker" "$revised" "$surge" "$clip" --index 45
python3 temporal_bench/recurrent_surge.py "$bank" "$worker" "$prism" "$arc" "$pair" --index 17 --complete --transfer
```

Choose new output paths. Even pair indices 0–46 skip a projection.
The following odd indices keep the phase sequence intact. Add
`--covered` to the subpixel command for averaged input.
