# Lift · Sharp detail and missed frames at 1.5× · 30 December 2026

[Prism](PRISM.md) follows up on the vertical half-pixel pan, small patches and isolated skips.

**Use the phase correction alone for recovery. Use the full Lift replay
to inspect sharper moving detail.** The phase correction keeps [Focal](FOCAL.md)
reconstruction intact. Full Lift improves all five pooled sharp scores on both
routes, including the original six pans. Balanced still leads on contrast.
The small scale sweep and a few individual pans show motion regressions.

These are opt-in host experiments. Both use jittered inputs, 20% sharpening
and software Vulkan on Mesa llvmpipe. GPU means the continuous shader.
Integer means the portable quantized worker with on-time replies. No Android
defaults, spatial models or single-frame paths changed. Device time, power,
driver precision and late accelerator replies remain untested.

## Moving detail

Nine sharp 720p → 1080p pans each follow 192 Sintel patches for twelve
moving frames. The first four columns are RMS errors in 8-bit luma codes.
Lower is better. Adjacent registers consecutive frames by interpolation.
Cycle registers frames exactly four apart. Fine measures high-pass error.
Contrast projects the output high-pass signal onto the target and divides
by target detail energy. One reproduces the target amplitude. This keeps
unrelated grain from counting as recovered detail in expectation.
See [Glide](GLIDE.md) for the method. Sintel © Blender Foundation,
www.sintel.org, CC BY 3.0.

| Sharp, all nine | Image | Adjacent | Cycle | Fine | Contrast |
|---|---:|---:|---:|---:|---:|
| Lab 13 Full | 5.290 | 4.350 | 4.521 | 4.998 | .3925 |
| Balanced GPU | 5.179 | 4.451 | 5.135 | 4.800 | .4789 |
| Focal GPU | 4.993 | 3.880 | 4.022 | 4.811 | .4144 |
| Lift GPU | 4.931 | 3.850 | 3.783 | 4.783 | .4253 |
| Balanced integer | 5.142 | 4.414 | 5.080 | 4.777 | .4845 |
| Focal integer | 4.957 | 3.848 | 3.968 | 4.779 | .4194 |
| Lift integer | 4.896 | 3.820 | 3.735 | 4.753 | .4309 |

Lift closes 17% and 18% of the remaining contrast gap on GPU and integer.
Every sharp pan gained contrast. Cycle error fell 5.95% and 5.85% overall.
Sheet 6, moving (0.75, −0.25), accounts for much of this. On the original
six, cycle still falls 1.807 → 1.766 GPU and 1.796 → 1.759 integer.
Contrast rises .3338 → .3470 and .3506 → .3644 there. Balanced reaches
.4289 and .4460.

**Where Focal still wins**

- At half a pixel vertically, sharp contrast rises .4065 → .4214 GPU and
  .4073 → .4225 integer. Cycle worsens 4.006 → 4.023 and 3.951 → 3.973.
  Both still beat Glide and Full. On sharp sheet 5, integer cycle rises
  5.37% to .769. The phase-only control reproduced Focal's sharp sheet 6
  and 8 pictures and scores on both routes.
- On the nine averaged pans, cycle improves 1.723 → 1.574 GPU and
  1.728 → 1.580 integer. Contrast drops .3332 → .3288 and .3479 → .3419.
  Fine error rises 0.10% and 0.24%.
- On separate small pans to 384 × 288, widths 252, 256 and 260 improve
  adjacent error 0.33–0.61% but increase image error 0.90–2.90% and cycle
  error 3.90–4.85%. A refit with 36 extra small training runs brought the
  width-256 integer cycle change to −0.19% but lost .0186 contrast on sharp
  sheet 6 and .0009 overall. It was rejected. At widths 128, 192, 240,
  272, 288 and 320 every display and history digest matched Focal, twelve
  clips per width per route. All 108 scale clips retain Focal's phases.
  The 36 older cadence controls retain its error locations.

## Recovery with the integer worker

These events change the sequence of game pictures while labels keep
advancing. Misses count wrong jitter phases from the first disruption
through frame 31. End counts clips still wrong at frame 31.
RMS weights clips equally and uses surviving frames from disruption onward.
The arrows compare Focal with the **phase-only** build. The last column
shows the cost of enabling full Lift on top. Both variants produced the
same phase stream in all 224 clips.

| Schedule | Clips | Misses | End | RMS | Lift RMS |
|---|---:|---:|---:|---:|---:|
| Stalled | 16 | 10 → 6 | 3 → 2 | 2.614 → 2.536 | 2.561 |
| Rapid | 16 | 17 → 17 | 1 → 1 | 2.746 → 2.746 | 2.777 |
| All six original bursts | 96 | 132 → 128 | 10 → 9 | 2.999 → 2.988 | 3.028 |
| Split burst | 16 | 40 → 32 | 0 → 0 | 3.632 → 3.539 | 3.578 |
| Triple skip | 16 | 35 → 35 | 2 → 2 | 2.916 → 2.916 | 2.970 |
| Spaced skips | 16 | 33 → 31 | 2 → 2 | 3.116 → 3.040 | 3.114 |
| Restart | 16 | 13 → 13 | 2 → 2 | 2.382 → 2.382 | 2.415 |
| All events including isolated skips and stops | 224 | 272 → 256 | 16 → 15 | 2.883 → 2.862 | 2.901 |

The first two rows are part of the 96. The combined total also includes
48 isolated skips and 16 sudden stops. Full missed 1,125 phases and
ended wrong 58 times. Focal and both controls missed 48 before disruption.
Crest reported 37 split and six stall misses. The phase correction
eliminates the split regression and ties Crest's stall count. Crest still
has slightly lower stall RMS at 2.533.

Only six phase-only outputs differ from Focal. Pilot 2 clears the four
false corrections at frames 28–31. Split clips 27 and 29 save three and
five misses. Spaced clip 1 saves two. Isolated skip 23 saves three,
but **skip 4 newly misses frame 22**. Phase-only therefore improves
five clips and regresses one. The 32 spaced and restart clips use
disjoint patches from the training split and new timings. The earlier
cases informed development. Treat this as a controlled replay comparison,
with no claim of an independent game test.

## What changed

The phase shader asks for a better match before accepting one missing
projection on a fast pan. It also tests a two-step jump against older
evidence and starts the existing bounded follow-up when confidence
is high. The phase-only build pins all other shaders to Focal.

Full Lift also retains more aligned history on coherent diagonal motion.
It adjusts the cubic reconstruction and the contribution of the spatial
model. A separate rank-five fit combines 20 signed detail terms with
16 context features including phase, direction and confidence. Its
display correction is capped at seven more luma codes and fades from
three to fifteen codes of local range. Only the reconstruction change
feeds history. Both changes fade with input-to-output pixel area, rising
from .40 to .432 and falling from .456 to .50. They reuse existing texture
reads and attachments. The added projections still cost arithmetic.

The fit used 18 training replays, ten sharp and eight averaged. The
highest-contrast 768 patches among the first 2,520 training tiles were
shuffled into four sets of 192 and reused at different velocities.
A regularized least-squares solution initialized the factors by SVD.
L-BFGS optimized normalized image, adjacent, cycle and fine error with
motion penalties and a reward for target-aligned sharp contrast. The
reported scores use compiled, rounded output. The [frozen weights](../temporal_bench/recurrent_lift.json) and
[builder](../temporal_bench/recurrent_lift.py) support replay. Fitting intermediates are separate.

## Reproduce

The [observations](evidence/temporal/recurrent-30/lift.json) join the
[Focal baseline](FOCAL.md#replay) by input hashes. The [auditor](../temporal_bench/lift_results.py) also
checks worker replies, targets, schedules, phase errors and source pins.
In a full checkout use Python 3.11+ with NumPy from the integration's
ZeroSR directory. Review archives omit build tools and trial factors.

```sh
python3 temporal_bench/lift_results.py
python3 temporal_bench/recurrent_lift.py "$out" --tools "$ndk/shader-tools/linux-x86_64"
python3 temporal_bench/recurrent_lift.py "$ctrl" --tools "$ndk/shader-tools/linux-x86_64" --phase-only
LIVE_REPLAY=0 ZERO_POST_MOTION=0 ZERO_REPLAY_CACHED=0 sh "$out/temporal_bench/build_chain.sh" "$cpp" "$lift"
LIVE_REPLAY=0 ZERO_POST_MOTION=0 ZERO_REPLAY_CACHED=0 sh "$ctrl/temporal_bench/build_chain.sh" "$cpp" "$phase"
python3 temporal_bench/recurrent_subpixel.py "$bank" "$worker" "$lift" "$row" --route worker --sheet 8
python3 temporal_bench/recurrent_reentry.py "$bank" "$worker" "$full" "$focal" "$lift" "$clip" --phase-only "$phase" --index 3
```

Use new output paths, the pinned NDK 28.2.13676358 shader tools and
the software Vulkan settings described in Focal. The four-arm reentry
example reproduced every frame digest, error and phase on the rebuilt
host programs. Indices 0–15 exercise spaced skips and 16–31 exercise
restarts. The sharp and averaged sweeps use sheets 0–8 on both routes.
