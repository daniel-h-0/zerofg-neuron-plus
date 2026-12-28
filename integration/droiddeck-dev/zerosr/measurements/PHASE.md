# Recovering the four-phase sequence · 26 December 2026

For the 27 December revision see [tracking through a pan](TRACKING.md).
It rechecks the same 2,582 trials alongside the registered game windows.

A duplicate picture can have a fresh label. An overlay can also leave
most pixels unchanged while the game underneath advances normally.
Guess wrong and the temporal filter can move the entire image by a
fraction of a pixel. This affects the four-phase GPU and NPU paths.
Single-frame ZeroSR has no phase to estimate.

The revised [phase vote](../compositor/jsr_acc_phase.frag) samples 40
scattered locations in the existing quarter-size luma texture. It
tracks whether much of the scene changed on the previous draw. Quiet
regions need stronger tile evidence for a phase correction. After an
active frame, no changed probes plus weak support for the current label
can signal a repeat. A direct match on the next frame can clear it.
This adds reads to the small phase pass. It reuses the texture and
draws already in the pipeline. The extra reads are gated on continuous
scaling. Their cost on the handheld is open.

The current pass remembers a repeat for up to 16 draws. When the
queue catches up later, agreement between the last picture and earlier
samples can justify advancing one phase. Returning to the submitted
phase or receiving revised labels clears that hint. The countdown fits
in the existing half-precision flag channel. It adds no texture reads.

For the [later test with sparse texture](#light-without-a-textured-border),
the detector also checks a minimum vote count when a large share of
the picture changes brightness. The initial table below predates R3.

## Did the detector choose the right jitter?

Each entry counts wrong decisions after the event, or all wrong
decisions if the test has no event. Include CPU and shader rotations.
Lab 13 uses Full. Prior uses the first version of the current temporal
filter. Revision adds the probes. Recovery adds the countdown
and the stricter check immediately after a repeat. All use the
laptop Vulkan replay and 20% display sharpening.

| Input or fault | Runs | Votes | Lab 13 | Prior | Revision | Recovery |
|---|---:|---:|---:|---:|---:| ---: |
| Original labels | 39 | 1,749 | 14 | 0 | 0 | 0 |
| Starts with a wrong label | 117 | 5,247 | 368 | 319 | 307 | 307 |
| Known drops, correct labels | 351 | 14,044 | 179 | 86 | 69 | 69 |
| Labels suddenly advance | 819 | 28,071 | 1,051 | 541 | 535 | 535 |
| Only a window updates | 110 | 4,370 | 1,836 | 1,827 | 0 | 0 |
| Window updates and labels advance | 54 | 1,584 | 206 | 204 | 41 | 41 |
| Unannounced repeats and skips | 1,092 | 38,142 | 3,458 | 3,415 | 1,928 | 1,317 |

The window tests check both failure directions. On correct labels,
the prior detector was still wrong at the end of 46 of 110 runs.
With a true shift the revision had 41 errors across nine runs and
recovered in all 54. The revision also made zero errors in the
10,362 votes before unannounced events. Lab 13 made 231.

The countdown helped most when the queue caught up later. Errors
after a six-frame delay fell from 370 to 169. Two delays followed by
two advances fell from 666 to 298. One immediate repeat improved
from 19 to 18 while double repeats regressed from 56 to 60. Thirteen
of 1,092 runs ended wrong, down from 18. Skips without any repeat
remain difficult. One and two skips cost 307 and 313 votes respectively.

## Light without a textured border

The [R4 lighting update](PLACEMENT.md#keeping-real-light-changes)
improved how the filter follows real brightness changes. It also
exposed a camera problem. With no textured border on a light chart,
many of the 40 probes could change while very few tiles supplied
usable motion. A handful of votes could then win by a large fraction.

The continuous paths now require support equivalent to twelve tiles
before overriding an uninterrupted label if all of these hold.

* At least 20 probes changed, and fewer than 96 tiles can vote.
* The prior rotation is zero, with no gap or pending repeat recovery.

The rule uses the existing weighted counts. It adds a comparison in
the seven-pixel phase pass, with no new reads, buffers or passes.
Applying the minimum even when most probes stayed the same caused
68 additional mistakes in one small-window test. Two clips stayed
misaligned through the last picture. Keeping the probe condition
restored both.

These are [laptop Vulkan replays](evidence/temporal/sparse-26.json)
with the camera detector free to choose. Each lighting row uses four
sizes and 148 decisions. Image RMS averages the errors in twelve
regions, in 8-bit luma levels, including misaligned draws. The first
row informed the rule. The second varies phase, size and amplitude.

| No textured border | Wrong on R3 | R4 | R4 with check | Image on R3 | R4 | R4 with check |
|---|---:|---:|---:|---:|---:|---:|
| Twelve light periods | 15 | 54 | 0 | 4.172 | 3.251 | 2.928 |
| Independent flashes | 23 | 8 | 0 | 4.956 | 1.930 | 1.872 |
| Phase offset, noise and drift | 0 | 0 | 0 | 2.105 | 2.105 | 2.105 |

Twenty-four additional scenes have a small textured object against
a smooth background. The check made zero mistakes in 888 aligned
decisions. Advancing the labels by one, two or three positions on the
same inputs is much harder. R4 with and without the check made the
same 649 mistakes in 1,944 post-shift decisions. In 21 of 72 runs
the last frame was still wrong. R3 made 681 mistakes and finished
wrong in 22 runs. In the separate set of 24 mirror-padded gameplay
windows all three builds missed 22 of 1,016 decisions. Three runs
were affected and one finished wrong. The [window image scores](PANEL.md)
isolate reconstruction with a known phase order.

R3, R4 and R4 with the check chose identical rotations in all 2,582
stress runs listed above. Of 93,207 scored decisions, 2,260 were
wrong. The 19,614 decisions before events were all correct. The
check preserved all R4 outputs on 32 textured charts, 126 original
bursts, 144 stationary renders, 96 moving renders and 192 resampled
game replays. The Android library passed the host ABI check. These
are host results with predicted NPU replies wherever applicable.

## What does a wrong vote cost?

The [hitch comparisons](evidence/temporal/hitches-26.json) score the
**picture that arrived**, including repeats. The ledger still advances.
NPU responses follow their input pictures. Motion compares the same
point in the scene, excluding jumps across missing motion fields.
Image error includes those frames. Each run has equal weight. Negative
values mean less error. Wins and losses compare image error.

| Test | Change from | Wrong votes | Image | Motion | Wins / losses |
|---|---|---:|---:|---:|---:|
| 144 faults, GPU | Revision | 605 → 362 | −3.25% | −7.41% | 66 / 0 |
| Same, NPU estimate | Revision | 605 → 362 | −3.34% | −7.62% | 66 / 0 |
| Same, GPU | Lab 13 Full | 799 → 362 | −9.31% | −17.45% | 134 / 10 |
| Same, NPU estimate | Lab 13 Full | 799 → 362 | −11.29% | −20.71% | 140 / 4 |
| 192 additional faults, GPU | Revision | 1,050 → 540 | −8.95% | −16.31% | 114 / 7 |
| Same, GPU | Lab 13 Full | 1,222 → 540 | −14.17% | −29.47% | 175 / 17 |

The first set uses six schedules on each of the 24 [1080p challenge
paths](CONTINUOUS.md), with 5,868 locked decisions. The new pass
finished in phase in all 144. In 24 extra normal controls, every
continuous output matched the original. Lab 13 Full at 1280 × 720
on the stationary mixed scene produced a different hash with the same
four scores. Both hashes are recorded. Five more runs matched one
another. Compared to the saved RGB gallery, three channel values out
of 211,507,200 scored differed by one code value.

The second set uses two new schedules on 24 [720p paths](SOURCES.md)
with four input filters, giving 5,856 decisions. Eight runs finished
wrong, down from nine. Seven losses against Revision include the
781 × 433 forest strafe with coverage, up 8.80% in image error and
36.03% in motion error. Treat the result as a reduction in damage.
A repeated frame and a static scene can still look alike.

## Reproduction and controls

[phase-26.json](evidence/temporal/phase-26.json) holds the arm hashes,
per-test counts, failed final streams, source frame numbers and input
hashes. Each stream entry lists length, label and RGBA SHA-256 hashes,
then frame numbers. Use [slip.py](../temporal_bench/slip.py) with
`--grid full` on Lab 13, `--grid any` on both continuous chains.

* Ten rendered and 29 recorded streams at 1280 × 720 each run 34
  original or altered label schedules. Seven received pictures warm
  up the vote. `--drop` uses the actual nonzero frame number. `--at`
  takes a zero-based row index. The drop periods, slip indices and
  rotations are in the original and extra groups.
* Use `--window` 1–10 for the 11 named window streams. Use 8, 9 and
  11–14 with `--window-lead 1 --at 18` on the nine window-shift
  streams. The rest of the screen stays dark or frozen.
* For each of the seven `--pictures` events run at 16, 11, 17, 22.
  The 30-picture b_whip queue uses 16, 11, 13, 14 to leave room
  for both advances. Score against the phase of the actual picture
  on each row. One or two skipped pictures shorten the stream.
* The 2,582 runs per arm share source material. These are stress
  tests used in development. Their frequencies do not predict the
  chance of a hitch during play.

On the independent [size comparisons](CONTINUOUS.md), all 248
GPU and all 248 NPU-reference output hashes matched the prior
version, with 3,548 locked frames per route and no wrong votes.
The [recording comparisons](RECORDINGS.md) include a separate
known-phase control. These checks cover the replayed inputs.
The NPU results here use host predictions.

[phase-recovery-26.json](evidence/temporal/phase-recovery-26.json)
binds the new shader to those controls. Both routes also retained
identical output on 96 jittered source tests and 112 replays from
recordings per route. All 64 GPU and 64 fallback size transitions
matched the registered results. For hitch tests use
[hitches.py](../temporal_bench/hitches.py), with `--sources` on
the second set. To recompute the table from this directory run

```sh
python3 ../temporal_bench/hitch_pairs.py evidence/temporal/hitches-26.json
python3 ../temporal_bench/hitch_pairs.py evidence/temporal/hitches-26.json --against full
```
