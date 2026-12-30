# Beam · Sharp detail and recovery at 1.5× · 30 December 2026

[Flint](FLINT.md) follows up on fast pans and tests when to resume a
paused queue. Beam remains a useful control for queue recovery.

**Beam recovers 14% of [Arc](ARC.md)’s remaining contrast gap to
Balanced on the GPU route and 15% on the integer route** on the
original six sharp pans. Both routes reduce all four pooled errors
on those six, on all nine sharp pans and on all nine averaged pans.
Balanced retains more contrast on sharp input. Small averaged patches
are a weaker case for Beam.

Beam is an opt-in replay. These tests use four-phase jitter, 20%
sharpening and software Vulkan. GPU denotes the continuous shader.
Integer denotes the portable quantized worker with on-time replies.
Neither route measures an Android device. The spatial networks,
Android defaults and release packages are unchanged.

## Moving detail

Each 720p sheet becomes a 1080p image. Each trajectory tracks 192
different Sintel patches over twelve moving frames. The same patches
repeat across footprints and routes. The original six and extended nine
overlap and helped select the candidate.

Lower error is better in the four RMS columns, measured in 8-bit luma
codes. Adjacent registers successive residuals. Cycle compares them
four frames apart with exact alignment. Fine compares high-pass
signals. Contrast measures the component aligned with target detail.
One matches the target amplitude. See [Glide](GLIDE.md) for the method.
Sintel © Blender Foundation, www.sintel.org, CC BY 3.0.

### Original six sharp pans

| Replay | Image | Adjacent | Cycle | Fine | Contrast |
| --- | ---: | ---: | ---: | ---: | ---: |
| Lab 13 Full | 3.481 | 3.050 | 2.384 | 3.360 | 0.3253 |
| Balanced GPU | 3.303 | 2.784 | 2.492 | 3.173 | 0.4289 |
| Arc GPU | 3.044 | 2.346 | 1.692 | 3.073 | 0.3677 |
| Beam GPU | 3.030 | 2.337 | 1.684 | 3.066 | 0.3763 |
| Balanced integer | 3.269 | 2.770 | 2.481 | 3.150 | 0.4460 |
| Arc integer | 2.999 | 2.324 | 1.681 | 3.033 | 0.3834 |
| Beam integer | 2.985 | 2.315 | 1.674 | 3.026 | 0.3927 |

### All nine sharp pans

| Replay | Image | Adjacent | Cycle | Fine | Contrast |
| --- | ---: | ---: | ---: | ---: | ---: |
| Lab 13 Full | 5.290 | 4.350 | 4.521 | 4.998 | 0.3925 |
| Balanced GPU | 5.179 | 4.451 | 5.135 | 4.800 | 0.4789 |
| Arc GPU | 4.829 | 3.773 | 3.705 | 4.673 | 0.4373 |
| Beam GPU | 4.821 | 3.762 | 3.699 | 4.667 | 0.4411 |
| Balanced integer | 5.142 | 4.414 | 5.080 | 4.777 | 0.4845 |
| Arc integer | 4.793 | 3.743 | 3.657 | 4.641 | 0.4427 |
| Beam integer | 4.785 | 3.732 | 3.650 | 4.635 | 0.4468 |

### All nine averaged pans

| Replay | Image | Adjacent | Cycle | Fine | Contrast |
| --- | ---: | ---: | ---: | ---: | ---: |
| Lab 13 Full | 4.979 | 3.626 | 1.848 | 5.210 | 0.2888 |
| Balanced GPU | 4.651 | 3.441 | 2.117 | 4.956 | 0.3351 |
| Arc GPU | 4.509 | 3.272 | 1.554 | 4.868 | 0.3439 |
| Beam GPU | 4.500 | 3.271 | 1.545 | 4.865 | 0.3468 |
| Balanced integer | 4.596 | 3.429 | 2.140 | 4.905 | 0.3470 |
| Arc integer | 4.453 | 3.255 | 1.557 | 4.817 | 0.3546 |
| Beam integer | 4.445 | 3.254 | 1.548 | 4.813 | 0.3578 |

The fraction recovered is (Beam − Arc) / (Balanced − Arc) on unrounded
contrast. On the original six the cycle reduction is 0.46% on GPU and
0.45% on integer. Across all nine sharp pans the contrast gap closes
by about 9% on GPU and 10% on integer. On the nine averaged pans cycle
falls 0.58% and 0.56% respectively. All 36 phase streams match Arc.

Among the six sharp pans on each route, five gain contrast, all six
improve adjacent error and four improve cycle error. The +1.25
horizontal pan reduces cycle error by 2.21% on GPU and 2.25% on
integer. The −0.75 vertical pan loses about 0.05% of contrast and
adds about 0.03% to cycle error.

Individual pans still trade detail for stability. Sharp horizontal
motion at −1.5 pixels per frame raises cycle error by 1.83% on GPU
and 1.82% on integer. At +0.5 vertically, sharp cycle error rises by
only 0.00003 on each route. The large averaged −0.75 horizontal pan
also loses about 1.7% on cycle.

### Small patches

The following changes are percentages in pooled RMS error from Arc.
The last column shows absolute contrast. These 24 clips cover six
velocities with both signs on different sets of twelve patches each.
All 48 phase streams match Arc.

| Input | Image | Adjacent | Cycle | Fine | Contrast |
| --- | ---: | ---: | ---: | ---: | ---: |
| Sharp · GPU | +0.18% | −0.04% | −0.35% | −0.04% | 0.5529 → 0.5594 |
| Sharp · integer | +0.38% | +0.09% | −0.14% | +0.09% | 0.5854 → 0.5921 |
| Averaged · GPU | +0.05% | +0.11% | +1.49% | −0.07% | 0.4332 → 0.4401 |
| Averaged · integer | +0.03% | +0.13% | +1.89% | −0.07% | 0.4569 → 0.4645 |

Contrast rises on both footprints. The slower diagonals account
for most of the cycle increase on averaged input.

### Across scales

Twelve small pans per input width, both footprints pooled, output
384 × 288. Negative numbers mean less RMS error than Arc.

| Width | Route | Image | Adjacent | Cycle |
| --- | --- | ---: | ---: | ---: |
| 252 | GPU | +0.35% | −0.16% | +0.65% |
| 252 | Integer | +0.38% | −0.11% | +0.72% |
| 256 | GPU | +0.13% | −0.12% | −0.17% |
| 256 | Integer | +0.14% | −0.12% | −0.20% |
| 260 | GPU | +0.05% | −0.67% | −0.43% |
| 260 | Integer | +0.08% | −0.63% | −0.44% |

Adjacent error improves at all three widths. Image error rises
slightly at each. Cycle improves at 256 and 260 but rises at 252.
At the other six widths (128, 192, 240, 272, 288, 320), all 144
displays and saved histories match Arc byte for byte. All 216 phase
streams match Arc. All 36 order checks preserve phase decisions,
even though 27 of those checks change the image.

## Recovery

All 456 clips simulate a moving 256 × 192 input and 384 × 288 output.
These tests use the integer route. Labels continue to advance even when
a game picture is skipped or repeated. The phase is correct when the
estimated offset matches the delivered jitter sequence modulo four.

Read each cell as Arc → Beam. **Wrong** counts misclassified frames
from the disruption onward. **Clean** counts clips with no such errors,
so higher is better. **End** counts clips still wrong at the final
arrival. **First** measures RMS luma error on the first affected arrival.
**RMS** covers that frame and the rest of the clip, weighting clips
equally. All but Clean favour lower values. A stall can repeat the same
image while the estimated phase changes. Check both image and phase.

### Earlier tests

| Test | Clips | Wrong | Clean | End | First | RMS |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Earlier suite | 224 | 255 → 201 | 151 → 161 | 15 → 5 | 3.008 → 3.030 | 2.888 → 2.762 |
| Stalled | 16 | 6 → 3 | 13 → 14 | 2 → 0 | 2.163 → 2.141 | 2.568 → 2.481 |
| Delayed | 16 | 15 → 5 | 13 → 15 | 1 → 0 | 2.683 → 2.659 | 3.068 → 2.649 |
| Drain | 16 | 16 → 9 | 10 → 11 | 1 → 0 | 2.105 → 2.047 | 2.714 → 2.529 |
| Pair | 16 | 22 → 24 | 11 → 10 | 0 → 0 | 3.364 → 3.537 | 3.132 → 3.043 |
| Long | 16 | 52 → 42 | 4 → 6 | 4 → 3 | 4.664 → 4.559 | 3.707 → 3.649 |
| Rapid | 16 | 17 → 21 | 10 → 9 | 1 → 1 | 2.422 → 2.373 | 2.766 → 2.832 |
| Triple | 16 | 35 → 26 | 9 → 9 | 2 → 0 | 2.941 → 2.965 | 2.944 → 2.763 |
| Split | 16 | 32 → 25 | 6 → 8 | 0 → 0 | 3.704 → 3.747 | 3.541 → 3.359 |
| Spaced | 16 | 31 → 22 | 9 → 11 | 2 → 1 | 2.552 → 2.907 | 3.093 → 2.815 |
| Restart | 16 | 13 → 6 | 12 → 15 | 2 → 0 | 2.516 → 2.454 | 2.426 → 2.170 |
| Skip | 32 | 8 → 8 | 27 → 27 | 0 → 0 | 3.082 → 3.095 | 2.562 → 2.487 |
| More skips | 16 | 8 → 10 | 11 → 10 | 0 → 0 | 3.427 → 3.440 | 2.777 → 2.835 |
| Stop | 16 | 0 → 0 | 16 → 16 | 0 → 0 | 2.333 → 2.338 | 2.166 → 2.167 |

Both methods have 48 wrong frames before the event and miss the
first affected phase in 41 of 224 clips. Beam improves later in the
sequence. It ends out of phase in five clips, down from fifteen.
Recovery RMS falls on 151 clips, ties on one and rises on 72. First
arrival RMS rises slightly overall. Stop keeps the jitter sequence
running while the camera stops, a different case from a queue stall.

On the 32 Triple and Split clips, seven have fewer phase errors
and none have more. Image RMS improves on 22 but rises on ten.
On Spaced and Restart, the clips still wrong at the end fall
from four to one. The first Spaced arrival gets worse even as
the full recovery error drops. Pair and Rapid both have more
wrong frames. Rapid also loses on image RMS.

### Skip or acceleration

These 136 clips stay separate from the 224 above. The camera moves
twice as far on a single arrival. On a skip, jitter advances twice.
On acceleration, jitter advances once. Pulse changes patches between
events. Surge and Transfer match the two events on the same patches.
All three sets predate Beam and are development controls.

| Test | Clips | Wrong | Clean | End | First | RMS |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Pulse · skip | 20 | 1 → 1 | 19 → 19 | 0 → 0 | 2.096 → 2.160 | 2.065 → 2.052 |
| Pulse · acceleration | 20 | 4 → 0 | 19 → 20 | 0 → 0 | 2.175 → 2.154 | 2.420 → 2.202 |
| Surge · skip | 24 | 9 → 9 | 18 → 18 | 0 → 0 | 3.568 → 3.605 | 2.892 → 2.814 |
| Surge · acceleration | 24 | 12 → 9 | 21 → 21 | 0 → 0 | 2.800 → 2.842 | 2.966 → 2.907 |
| Transfer · skip | 24 | 13 → 14 | 17 → 17 | 0 → 0 | 3.593 → 3.637 | 2.750 → 2.817 |
| Transfer · acceleration | 24 | 9 → 2 | 22 → 22 | 0 → 0 | 2.664 → 2.761 | 2.538 → 2.417 |

On Transfer the acceleration gain comes from two clips. Both
models have 22 clean acceleration runs, but Beam spends seven
fewer frames out of phase. The skip side loses a frame, with
higher first and recovery RMS. Acceleration errors also fall
on Pulse and Surge. Both keep their original skip counts. Before the
event, Pulse has two wrong phases with Arc and one with Beam. Surge
has two each. Transfer has none.

### New patches

The [Signal replay](../temporal_bench/recurrent_signal.py) compares
the frozen builds on 24 additional sets of twelve patches. The sets
are disjoint from the earlier small-patch checks and the first 284
rows reserved for fitting. These are more patches from the same Sintel
bank. They do not establish generalization to new games.

Each set uses a fixed velocity, start and input footprint across four
runs. A single skip and acceleration share camera positions. The burst
case skips 1, 2, 0, 0, 1 and 1 extra pictures over six arrivals. The
stall case repeats twice, catches up, advances once, repeats twice and
catches up again. Each event has twelve sharp and twelve averaged
runs with the same twelve velocities and different patches across
footprints.

| Test | Clips | Wrong | Clean | End | First | RMS |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| New patches | 96 | 106 → 87 | 67 → 71 | 8 → 6 | 2.833 → 2.712 | 2.756 → 2.630 |
| Isolated | 24 | 15 → 15 | 18 → 18 | 0 → 0 | 3.083 → 3.069 | 2.484 → 2.433 |
| Acceleration | 24 | 10 → 5 | 19 → 21 | 0 → 0 | 2.788 → 2.319 | 2.478 → 2.304 |
| Burst | 24 | 48 → 37 | 12 → 13 | 3 → 2 | 3.083 → 3.069 | 3.154 → 2.991 |
| Stall | 24 | 33 → 30 | 18 → 19 | 5 → 4 | 2.304 → 2.284 | 2.850 → 2.738 |

Beam reduces phase errors on six of the 96 clips and ties on the other
90. The gain is concentrated. Two burst clips account for all eleven
saved frames. On clip 86 the seven-frame error at 25–31 shrinks to
frames 29–30. Stall 27 recovers both final frames. Both builds have
24 wrong frames before disruption.

Recovery RMS improves in 60 clips and rises in 36. The sharp single
skips are still a weak point, with RMS rising from 2.741 to 2.746.
On clip 36 both models follow every phase correctly but RMS rises
from 4.432 to 4.612. On the averaged single skips it falls from 2.196
to 2.073. Six clips still end out of phase, four after stalls.


## How Beam works

Beam keeps Arc’s trained rank-four projection. The transition from local to frame-wide
motion agreement widens continuously around 1.5×, still gated by motion
and fractional confidence. Increasing retention reduces four-frame
variation. Stronger cubic and spatial terms restore some of the detail
lost in that step. Raising sharpness alone increased flicker in pilots.

The display projection now shares the existing eligible-detail branch.
That shortens the time intermediate values must stay live. Only local
features and the final projection gain relaxed precision. Sample
coordinates keep full precision. Colour compensation executes once on
each path before the extra display correction. Arc’s eleven-code clamp
and separation of display correction from recurrent history remain.

The phase pass extends its private state from nine to eleven texels.
One stores four relative costs, one per possible previous jitter phase.
The other tracks camera velocity and the number of consistent observations
used to estimate it. Each candidate transition removes both jitter
offsets from the observed displacement. It compares one to four steps
of motion, including a doubled camera step with intact jitter. Close
alternatives can correct an earlier mistake during cooldown.
After a repeat, the controller compares resuming the queue to catching
up by the number of repeated pictures.

The estimate uses existing fine motion. An extra optical flow fit
from the quarter-resolution pair gave similar results on the two
rapid-skip patterns and took additional samples. An earlier unrestricted
controller invented a slip on a steady half-pixel pan. Beam requires
an existing dispute, offset or recovery interval before rescoring.
A ledger revision discards these hypotheses. The additional phase
decisions apply only between source-to-output area ratios 0.40 and 0.50.

A correct phase does not guarantee a correct displacement. In an early
version, drift accumulated on repeated pictures. Stall RMS rose from
2.57 to 3.18 even as the phase count improved. Beam now forces zero
displacement while the repeat is active. It suspends the global motion
adjustment during recovery and leaves local motion in charge. A frame
whose label needs correction also loses the wider agreement window.

### Compiler measurements

| Pass | Replay | Registers | Waves | Instructions |
| --- | --- | ---: | ---: | ---: |
| Accumulate | Arc | 48 | 2 | 4361 |
| Accumulate | Beam | 24 | 4 | 4479 |
| Display | Arc | 48 | 2 | 4436 |
| Display | Beam | 24 | 4 | 4645 |
| Phase | Arc | 48 | 2 | 4451 |
| Phase | Beam | 48 | 2 | 4916 |

For each pinned fragment, a local Mesa 25.0.0-devel Turnip build
reported these static counters via
`VK_KHR_pipeline_executable_properties` with an emulated Adreno 740.
Waves are the maximum per core. Neither build showed private loads or
stores. The display passes regain occupancy at the cost of more
instructions. Phase stays at two waves and processes two more state
pixels. Actual precision, speed, power and late worker replies still
need mobile qualification.

## Reproduce

The [observations](evidence/temporal/recurrent-30/beam.json) include
the paired inputs, output digests, scores and compiler counters.
Use Python 3.11+ with NumPy from the integration’s ZeroSR directory.
The auditor joins the older evidence, checks source and shader identities,
verifies matched inputs and trajectories, and recounts phase errors.
To regenerate a clip use [Focal’s setup](FOCAL.md#replay) and the
[Arc executable](ARC.md#reproduce). Use new output paths.

```sh
python3 temporal_bench/beam_results.py
python3 temporal_bench/recurrent_beam.py "$out" --tools "$ndk/shader-tools/linux-x86_64"
LIVE_REPLAY=0 ZERO_POST_MOTION=0 ZERO_REPLAY_CACHED=0 sh "$out/temporal_bench/build_chain.sh" "$cpp" "$beam"
python3 temporal_bench/recurrent_subpixel.py "$bank" "$worker" "$beam" "$row" --route worker --sheet 4
python3 temporal_bench/recurrent_signal.py "$bank" "$worker" "$arc" "$beam" "$clip" --index 3
```

For averaged input add `--covered` to the subpixel command. Signal
indices 0–95 form 24 consecutive groups of four. Each group runs a single
skip, acceleration, two bursts and two stalls in that order.
