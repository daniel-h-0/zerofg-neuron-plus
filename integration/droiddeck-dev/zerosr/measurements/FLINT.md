# Flint · Moving detail and recovery after a pause · 30 December 2026

**Flint closes another 2.9% of [Beam](BEAM.md)’s remaining contrast
gap to Balanced on GPU and 3.3% on the integer route** on the original
six sharp pans at 1.5×. All four pooled errors fall on those six.
Across nine sharp pans, four-frame error falls but contrast slips
slightly. The phase shader now uses 24 registers in the offline
compile, down from 48.

**Keep Beam as the recovery reference.** Flint does better when a
paused game catches up on the Signal test, but it can make the same
choice when the game is still playing through a queue. The new
[release test](#two-pauses-on-the-same-patches) measures both cases
and a second, symmetric decision rule called Margin.

These are opt-in replays with four jitter phases and 20% sharpening.
The GPU route runs the continuous shader in software Vulkan. The
integer route uses the portable quantized worker with on-time replies.
The spatial networks, Android defaults and packages are unchanged.

## Moving detail

Nine 720p sheets each contain 192 different Sintel patches. Each pan
produces twelve moving frames at 1080p. Each footprint and route uses
the same patches. The original six are a subset of the nine. These
are development measurements.

Lower is better in the four RMS columns, in 8-bit luma codes. Image
compares with the high-resolution target. Adjacent compares registered
errors one frame apart. Cycle compares errors four frames apart with
exact alignment. Fine measures high-pass error. Contrast measures
target-aligned detail amplitude, where one matches the target. See
[Glide](GLIDE.md) for the method. Sintel © Blender Foundation,
www.sintel.org, CC BY 3.0.

### Original six sharp pans

| Replay | Image | Adjacent | Cycle | Fine | Contrast |
| --- | ---: | ---: | ---: | ---: | ---: |
| Lab 13 Full | 3.481 | 3.050 | 2.384 | 3.360 | 0.3253 |
| Balanced GPU | 3.303 | 2.784 | 2.492 | 3.173 | 0.4289 |
| Arc GPU | 3.044 | 2.346 | 1.692 | 3.073 | 0.3677 |
| Beam GPU | 3.030 | 2.337 | 1.684 | 3.066 | 0.3763 |
| Flint GPU | 3.024 | 2.334 | 1.678 | 3.062 | 0.3778 |
| Balanced integer | 3.269 | 2.770 | 2.481 | 3.150 | 0.4460 |
| Arc integer | 2.999 | 2.324 | 1.681 | 3.033 | 0.3834 |
| Beam integer | 2.985 | 2.315 | 1.674 | 3.026 | 0.3927 |
| Flint integer | 2.978 | 2.313 | 1.668 | 3.022 | 0.3945 |

### All nine sharp pans

| Replay | Image | Adjacent | Cycle | Fine | Contrast |
| --- | ---: | ---: | ---: | ---: | ---: |
| Lab 13 Full | 5.290 | 4.350 | 4.521 | 4.998 | 0.3925 |
| Balanced GPU | 5.179 | 4.451 | 5.135 | 4.800 | 0.4789 |
| Arc GPU | 4.829 | 3.773 | 3.705 | 4.673 | 0.4373 |
| Beam GPU | 4.821 | 3.762 | 3.699 | 4.667 | 0.4411 |
| Flint GPU | 4.817 | 3.762 | 3.694 | 4.666 | 0.4410 |
| Balanced integer | 5.142 | 4.414 | 5.080 | 4.777 | 0.4845 |
| Arc integer | 4.793 | 3.743 | 3.657 | 4.641 | 0.4427 |
| Beam integer | 4.785 | 3.732 | 3.650 | 4.635 | 0.4468 |
| Flint integer | 4.782 | 3.732 | 3.646 | 4.634 | 0.4467 |

### All nine averaged pans

| Replay | Image | Adjacent | Cycle | Fine | Contrast |
| --- | ---: | ---: | ---: | ---: | ---: |
| Lab 13 Full | 4.979 | 3.626 | 1.848 | 5.210 | 0.2888 |
| Balanced GPU | 4.651 | 3.441 | 2.117 | 4.956 | 0.3351 |
| Arc GPU | 4.509 | 3.272 | 1.554 | 4.868 | 0.3439 |
| Beam GPU | 4.500 | 3.271 | 1.545 | 4.865 | 0.3468 |
| Flint GPU | 4.504 | 3.271 | 1.537 | 4.867 | 0.3458 |
| Balanced integer | 4.596 | 3.429 | 2.140 | 4.905 | 0.3470 |
| Arc integer | 4.453 | 3.255 | 1.557 | 4.817 | 0.3546 |
| Beam integer | 4.445 | 3.254 | 1.548 | 4.813 | 0.3578 |
| Flint integer | 4.448 | 3.254 | 1.540 | 4.815 | 0.3568 |

The recovered share divides Flint’s gain over Beam by the gap from
Beam to Balanced, using unrounded contrast. On the original six, cycle
error falls 0.35% on GPU and 0.33% on integer. Contrast rises 0.41%
and 0.45%. Most of this gain comes from one horizontal pan.

* At −1.5 pixels per frame, sharp contrast rises 2.61% on GPU and
  2.84% on integer. Cycle error falls 1.17% and 1.19%.
* At +1.25 horizontally, contrast rises 1.07% and 1.12% but cycle
  error rises 1.21% and 1.22%. At +0.5 vertically, the displays
  match Beam exactly for both footprints and routes.
* At (+0.75, −0.25) with averaged input, cycle improves about 0.9%
  but contrast falls about 1.6%. Across all nine averaged pans,
  cycle improves 0.53% with a 0.08–0.09% image penalty. All 36
  wide phase streams match Beam.

### Small patches

The 24 small pans cover six velocities in both directions on
different patches. Each row pools twelve pans. The percentages are
RMS changes from Beam. The last column gives absolute contrast.

| Input | Image | Adjacent | Cycle | Fine | Contrast |
| --- | ---: | ---: | ---: | ---: | ---: |
| Sharp · GPU | −0.103% | −0.041% | −0.573% | −0.029% | 0.5594 → 0.5571 |
| Sharp · integer | −0.208% | −0.082% | −0.779% | −0.067% | 0.5921 → 0.5897 |
| Averaged · GPU | +0.078% | −0.099% | −1.236% | +0.060% | 0.4401 → 0.4354 |
| Averaged · integer | +0.158% | −0.097% | −1.452% | +0.155% | 0.4645 → 0.4588 |

All 48 phase streams match. The averaged cycle regression against
[Arc](ARC.md) shrinks from 1.49% to 0.24% on GPU and from 1.89% to
0.42% on integer. Both footprints lose some contrast compared with Beam.

### Across scales

Each input width has twelve small pans, both footprints pooled, at
384 × 288 output. These three widths show higher pooled errors than
Beam on both routes.

| Width | Route | Image | Adjacent | Cycle |
| --- | --- | ---: | ---: | ---: |
| 252 | GPU | +0.164% | +0.064% | +0.178% |
| 252 | Integer | +0.156% | +0.041% | +0.155% |
| 256 | GPU | +0.137% | +0.061% | +0.020% |
| 256 | Integer | +0.148% | +0.060% | +0.057% |
| 260 | GPU | +0.073% | +0.041% | +0.004% |
| 260 | Integer | +0.069% | +0.030% | +0.031% |

At widths 128, 192, 240, 272, 288 and 320 all 144 displays and
stored histories match Beam byte for byte. All 216 phase sequences
match. The 36 arrival-order controls keep the same phase decisions.
Twelve of their displays change.

## Recovery

The 520 clips simulate a 256 × 192 source and 384 × 288 output with
the integer worker. Labels advance even when the delivered picture
repeats or jumps. A correct phase matches its jitter modulo four.

**Wrong** counts incorrect phases from the disruption onward.
**Clean** counts clips with none. **End** counts clips still wrong
on arrival 31. **First** is image RMS on the first affected arrival.
**RMS** covers that arrival through the end with equal weight per
clip. Only Clean favours larger numbers. A hold can change the phase
without visibly changing the picture.

### Development controls

Read these first two tables as Beam → Flint. Combined pools the first
224 clips. The subgroups overlap that result.

| Test | Clips | Wrong | Clean | End | First | RMS |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Combined | 224 | 201 → 208 | 161 → 158 | 5 → 6 | 3.030 → 3.009 | 2.762 → 2.768 |
| Stalled | 16 | 3 → 4 | 14 → 14 | 0 → 1 | 2.141 → 2.142 | 2.481 → 2.516 |
| Delayed | 16 | 5 → 5 | 15 → 15 | 0 → 0 | 2.659 → 2.660 | 2.649 → 2.649 |
| Drain | 16 | 9 → 16 | 11 → 9 | 0 → 0 | 2.047 → 2.047 | 2.529 → 2.657 |
| Pair | 16 | 24 → 25 | 10 → 10 | 0 → 0 | 3.537 → 3.534 | 3.043 → 3.152 |
| Long | 16 | 42 → 42 | 6 → 6 | 3 → 3 | 4.559 → 4.558 | 3.649 → 3.648 |
| Rapid | 16 | 21 → 19 | 9 → 10 | 1 → 1 | 2.373 → 2.374 | 2.832 → 2.737 |
| Triple | 16 | 26 → 26 | 9 → 9 | 0 → 0 | 2.965 → 2.965 | 2.763 → 2.763 |
| Split | 16 | 25 → 26 | 8 → 6 | 0 → 0 | 3.747 → 3.747 | 3.359 → 3.348 |
| Spaced | 16 | 22 → 23 | 11 → 10 | 1 → 1 | 2.907 → 2.590 | 2.815 → 2.825 |
| Restart | 16 | 6 → 6 | 15 → 15 | 0 → 0 | 2.454 → 2.454 | 2.170 → 2.170 |
| Skip | 32 | 8 → 8 | 27 → 27 | 0 → 0 | 3.095 → 3.094 | 2.487 → 2.487 |
| More skips | 16 | 10 → 8 | 10 → 11 | 0 → 0 | 3.440 → 3.439 | 2.835 → 2.750 |
| Stop | 16 | 0 → 0 | 16 → 16 | 0 → 0 | 2.338 → 2.335 | 2.167 → 2.166 |

On these 224 clips both models have 48 wrong phases before disruption.
Flint has fewer errors after disruption in five clips, more in nine,
and ties in 210. Drain alone adds seven misses. In clip 39 of the
pilot the queue advances one step after two repeats. Beam misses only
frame 28. Flint misses frames 24–29. Rapid and the additional single
skips each improve by two frames. Split has slightly lower image RMS
but loses two clean clips.

Pulse, Surge, Transfer and Signal add 232 development clips. On
acceleration the camera advances twice while jitter advances once.
On isolated skips both advance twice. See [Beam](BEAM.md#recovery)
for the patch and delivery pairings.

| Test | Clips | Wrong | Clean | End | First | RMS |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Pulse · skip | 20 | 1 → 1 | 19 → 19 | 0 → 0 | 2.160 → 2.161 | 2.052 → 2.052 |
| Pulse · acceleration | 20 | 0 → 0 | 20 → 20 | 0 → 0 | 2.154 → 2.154 | 2.202 → 2.197 |
| Surge · skip | 24 | 9 → 9 | 18 → 18 | 0 → 0 | 3.605 → 3.599 | 2.814 → 2.808 |
| Surge · acceleration | 24 | 9 → 9 | 21 → 21 | 0 → 0 | 2.842 → 2.837 | 2.907 → 2.900 |
| Transfer · skip | 24 | 14 → 13 | 17 → 17 | 0 → 0 | 3.637 → 3.637 | 2.817 → 2.773 |
| Transfer · acceleration | 24 | 2 → 2 | 22 → 22 | 0 → 0 | 2.761 → 2.762 | 2.417 → 2.419 |
| Signal | 96 | 87 → 76 | 71 → 72 | 6 → 4 | 2.712 → 2.780 | 2.630 → 2.574 |
| Isolated | 24 | 15 → 15 | 18 → 18 | 0 → 0 | 3.069 → 3.067 | 2.433 → 2.432 |
| Acceleration | 24 | 5 → 6 | 21 → 20 | 0 → 0 | 2.319 → 2.625 | 2.304 → 2.349 |
| Burst | 24 | 37 → 39 | 13 → 12 | 2 → 2 | 3.069 → 3.067 | 2.991 → 3.001 |
| Stall | 24 | 30 → 16 | 19 → 22 | 4 → 2 | 2.284 → 2.284 | 2.738 → 2.461 |

Three of 24 Signal stall clips account for all 14 saved frames.
On clips 11 and 63 Flint eliminates a run of six misses each. Clip
59 contributes the other two. Signal acceleration and burst each
lose one clean clip.

### Two pauses on the same patches

The [release test](../temporal_bench/recurrent_resume.py) uses 16
previously unused sets of twelve patches from the same Sintel bank.
The auditor checks disjointness from the fitting rows and earlier
small-patch sets. The two footprints each use eight velocities on
different patches. Each set repeats the same start and velocity
under four delivery sequences. These 64 clips reuse content within
quartets. They cannot establish performance on unseen games.

* **Queued** repeats twice, advances one step, takes one ordinary
  step, repeats twice again and advances one step.
* **Caught** advances three steps after each pause.
* **Mixed** resumes one step first and catches up on the second release.
* **Rapid** skips 1, 1, 0, 2, 1, 0 and 1 extra pictures over seven
  arrivals without a pause.

Read both tables below as **Beam → Flint → Margin**. The first two
rows of the first table are older controls. Margin also ran on every
other earlier clip containing a repeated picture, 88 older clips in
total. We have no Margin results for the remaining 368 clips, large
pans or scale tests.

| Test | Clips | Wrong | Clean | End | RMS |
| --- | ---: | ---: | ---: | ---: | ---: |
| Drain | 16 | 9 → 16 → 9 | 11 → 9 → 11 | 0 → 0 → 0 | 2.529 → 2.657 → 2.529 |
| Stall | 24 | 30 → 16 → 32 | 19 → 22 → 18 | 4 → 2 → 5 | 2.738 → 2.461 → 2.775 |
| New Set | 64 | 61 → 92 → 61 | 52 → 41 → 52 | 2 → 6 → 2 | 2.426 → 2.578 → 2.416 |
| Queued | 16 | 8 → 25 → 8 | 15 → 8 → 15 | 0 → 2 → 0 | 2.264 → 2.616 → 2.263 |
| Caught | 16 | 10 → 10 → 10 | 15 → 15 → 15 | 1 → 1 → 1 | 2.205 → 2.167 → 2.162 |
| Mixed | 16 | 8 → 22 → 8 | 15 → 11 → 15 | 0 → 2 → 0 | 2.245 → 2.555 → 2.241 |
| Rapid | 16 | 35 → 35 → 35 | 7 → 7 → 7 | 1 → 1 → 1 | 2.920 → 2.920 → 2.920 |

**First** and **Second** count wrong phases on the release itself,
each out of 16. **Interval** includes the first release and the next
ordinary step. **Remainder** includes the second release through the
last arrival. These windows exclude the holds.

| Delivery | First | Interval | Second | Remainder |
| --- | ---: | ---: | ---: | ---: |
| Queued | 1 → 5 → 1 | 2 → 8 → 2 | 1 → 4 → 1 | 2 → 9 → 2 |
| Caught | 1 → 1 → 1 | 2 → 2 → 2 | 1 → 1 → 1 | 4 → 4 → 4 |
| Mixed | 1 → 5 → 1 | 2 → 8 → 2 | 1 → 3 → 1 | 2 → 6 → 2 |

On the 64 new clips Flint introduces 31 misses in eleven runs.
All are in Queued or Mixed. The two sequences present identical
evidence through the first release. On clip 34 the first wrong
decision persists through the second pause and the end of the clip.

Margin restores Beam’s phase stream on all 64 clips. Its pooled
RMS falls about 0.44% from Beam, mostly on catch-up. This is a narrow
gain. Thirteen clips improve, 32 tie and 19 regress. Rapid still
accounts for 35 misses, and the symmetric rule gives up the stall
gain on Signal. The next test should separate uncertainty about
velocity from uncertainty about the jitter phase after a pause.

## How Flint works

Flint keeps Arc’s trained rank-four projection. The changes affect
history reconstruction and phase selection. When two adjustments to
slow diagonal motion overlap, the shader reduces the cubic contribution
and keeps more history. At high horizontal speed with reliable
motion, it gives the current picture and spatial detail more weight.
This makes the −1.5 pan clearer and leaves a stability cost at +1.25.

The tracker now reconsiders a decision during cooldown or when new
evidence disagrees with the last accepted phase. It requires a larger
cost advantage during cooldown. After exactly two repeats, a one-step
release and a three-step catch-up imply opposite jitter phases. The
shader compares two possible displacements using 96 locations on the
existing quarter-resolution luma pair. For each displacement it shifts
each lookup by half the distance in opposite directions, caps each
absolute residual at 0.08 and sums. If the larger sum is at most 0.25
it keeps the earlier decision.

On informative pairs Flint chooses the queue when its loss is less
than 69% of the catch-up loss. Otherwise it selects catch-up. Margin
changes only this rule. It requires the lower loss to be less than
84% of the higher one regardless of direction. It falls back to the
motion decision when neither case is convincing. Both rules were
fixed before viewing the 64 new outcomes.

### Compiler measurements

| Pass | Replay | Registers | Waves | Instructions |
| --- | --- | ---: | ---: | ---: |
| Accumulate | Beam | 24 | 4 | 4479 |
| Accumulate | Flint | 24 | 4 | 4551 |
| Display | Beam | 24 | 4 | 4645 |
| Display | Flint | 24 | 4 | 4679 |
| Phase | Beam | 48 | 2 | 4916 |
| Phase | Flint | 24 | 4 | 4121 |
| Phase | Margin | 24 | 4 | 4124 |

These are static counters for the pinned fragments in a local Mesa
25.0.0-devel Turnip build with an emulated Adreno 740. Waves means
the maximum per core. Both display passes still fit in 24 registers.
The phase shader processes one 40-tap vote loop in five groups of
eight in the same addition order, reducing the number of intermediate
values it needs to keep live. Neither build shows private loads or
stores. Margin reuses Flint’s display shaders.

Instruction counts do not measure executed work. Each phase fragment
taking the release branch makes 384 additional texture lookups.
Display instruction counts also rise. Device timing, power, precision
and late worker replies still need testing.

## Reproduce

The [observations](evidence/temporal/recurrent-30/flint.json) contain
input and output digests, scores and compiler counts. The auditor
checks the builders and matched test conditions, recounts errors, and
verifies that identical prefixes in the paired deliveries agree on
phase and scored image error until the first differing arrival.

Use Python 3.11+ with NumPy from the integration’s ZeroSR directory.
For rendering, follow [Focal’s setup](FOCAL.md#replay) and build
[Beam](BEAM.md#reproduce) first. Use fresh output paths.

```sh
python3 temporal_bench/flint_results.py
python3 temporal_bench/recurrent_flint.py "$out" --tools "$ndk/shader-tools/linux-x86_64"
LIVE_REPLAY=0 ZERO_POST_MOTION=0 ZERO_REPLAY_CACHED=0 sh "$out/temporal_bench/build_chain.sh" "$cpp" "$flint"
python3 temporal_bench/recurrent_subpixel.py "$bank" "$worker" "$flint" "$row" --route worker --sheet 5
python3 temporal_bench/recurrent_resume.py "$bank" "$worker" "$beam" "$flint" "$clip" --index 0
```

Use `--route gpu` to run the continuous shader. Add `--covered` for
averaged input. The release indices 0–63 cover 16 quartets in queue,
catch-up, mixed and rapid order. To compare the symmetric threshold
repeat the build with `recurrent_margin.py` and separate output paths.
Pass the resulting executable in place of `"$flint"` and add
`--margin` to the release command.
