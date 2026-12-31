# Swell · detail in motion and recovery after skips · 31 December 2026 UTC

**Use Swell for the next comparison with [Tide](TIDE.md). Keep the
shipping profiles unchanged.** Swell narrows the gap to Balanced’s
detail in both directions and fixes the cycle error increase
on the steeper diagonal. A second reverse pan still loses a little
contrast. Rapid skips remain a release risk.

These are four-phase history replays under software Vulkan. The GPU
column uses the GPU reconstruction shader. The integer path simulates
on-time worker replies. Neither measures a device, late NPU replies,
or a game with jitter disabled. No weights, full-resolution fragment
shaders, controller defaults or worker protocols change.

## Sharp detail at 1.5×

Each direction uses the same 192 patches at 1280 × 720 → 1920 × 1080,
12 moving arrivals and 20% sharpening. Forward moves (+1.25, −0.5)
output pixels per arrival. Reverse negates both axes. Four RMS errors
in 8-bit luma units measure image error, its changes over one and four
arrivals, and fine texture error. Aligned contrast is the projection
of recovered high frequencies onto the target. One is ideal. This
prevents uncorrelated grain from counting as recovered texture.

| Direction | Route | Method | Image ↓ | Adjacent ↓ | Cycle ↓ | Fine ↓ | Contrast ↑ |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: |
| Forward | Lab 13 | Lab 13 Full | 4.83527 | 4.75549 | 4.79503 | 4.49949 | 0.27108 |
| Forward | GPU | Balanced | 4.01170 | 3.49398 | 4.46531 | 4.11837 | 0.39026 |
| Forward | GPU | Tide | 3.75505 | 2.90485 | 2.79647 | 3.91296 | 0.33259 |
| Forward | GPU | Swell | 3.73799 | 2.90321 | 2.79344 | 3.90015 | 0.33759 |
| Forward | Integer | Balanced | 3.98495 | 3.47993 | 4.44304 | 4.10418 | 0.40130 |
| Forward | Integer | Tide | 3.72544 | 2.88370 | 2.77171 | 3.87691 | 0.34261 |
| Forward | Integer | Swell | 3.70819 | 2.88188 | 2.76622 | 3.86449 | 0.34756 |
| Reverse | Lab 13 | Lab 13 Full | 3.67292 | 3.49971 | 3.08377 | 4.04008 | 0.32735 |
| Reverse | GPU | Balanced | 3.63807 | 3.59691 | 3.64218 | 3.93640 | 0.39906 |
| Reverse | GPU | Tide | 3.59418 | 2.95472 | 2.53052 | 3.83263 | 0.34442 |
| Reverse | GPU | Swell | 3.48505 | 2.86771 | 2.31539 | 3.77659 | 0.35469 |
| Reverse | Integer | Balanced | 3.61656 | 3.57859 | 3.64217 | 3.92014 | 0.41022 |
| Reverse | Integer | Tide | 3.57004 | 2.93664 | 2.52674 | 3.79778 | 0.35456 |
| Reverse | Integer | Swell | 3.46059 | 2.84826 | 2.31284 | 3.74093 | 0.36500 |

Swell closes 8–9% of the **remaining** Tide-to-Balanced contrast gap
forward and 18–19% in reverse. Divide the increase over Tide by the
difference between Balanced and Tide. The remaining shortfall is
about 13.4% forward and 11.1% in reverse. Both sharp directions beat
Lab 13 Full on all five measures.

When the instantaneous and smoothed velocities disagree, the vertex
shader gives the smoothed displacement more weight. It measures the
fractional part again **after** correction. This keeps a raw estimate
near a whole pixel from suppressing fractional history at a corrected
position. A small increase in detail confidence grows with displacement
disagreement only inside the existing scale, spacing and motion gates.
Increasing confidence uniformly recovered more contrast but raised
forward cycle error. Phase voting still uses the original flow.

### Check for excess texture

For target fine detail *t* and reconstructed detail *d*, fit a single
gain *g* = sum(*d* × *t*) / sum(*t*²). Aligned contrast reports *g*.
Also inspect the RMS of *d* − *g* × *t*. This is the part of the fine
texture that the target cannot explain by that gain. It includes
misalignment, ringing and noise. A blurred image can score well on
this diagnostic, so keep it separate from the five ranking measures.

| Direction | Route | Lab 13 Full | Balanced | Tide | Swell |
| --- | --- | ---: | ---: | ---: | ---: |
| Forward | GPU | 2.51413 | 2.68653 | 1.90725 | 1.92662 |
| Forward | Integer | 2.51413 | 2.72956 | 1.92476 | 1.94387 |
| Reverse | GPU | 2.11293 | 2.45582 | 1.85086 | 1.83006 |
| Reverse | Integer | 2.11293 | 2.50032 | 1.87230 | 1.85128 |

Residual texture rises about 1% forward versus Tide, and falls about
1.1% in reverse. Both sit below Balanced and Full on these pans. Keep
the original game checks for sky grain and regular grids.

### Check the other pans separately

On sheet 5 at (−1, +0.75), integer cycle error falls from 2.24721
to 2.08049, below Coast Recovery’s 2.21729. GPU error falls from
2.24852 to 2.08454. Aligned contrast rises on both paths and the
opposite direction improves on all five measures. On sheet 2 at
(−1.25, +0.5), cycle error falls 6.4–6.5% but aligned contrast falls
0.37%. The other direction matches Tide. These are different motions
on reused validation sheets. They stay outside the six- and nine-pan
averages.

Only the fast sharp pan changes on the original six and expanded nine.
All averaged full-size outputs, including the reverse, match Tide.
So do 48 small-pan checks, 16 intermediate-size replays, 36 delivery
orders and 216 ratio checks at nine widths, including the phase and
stored history on the ratio checks. The smaller targets do not fully
activate the wide-frame sampling correction. A full-size dynamic
resolution sweep near 1.5× is still an acceptance test.

## Recovery

For a possible double loss, compare the observed displacement
with three camera steps plus the change in jitter. Test that against
one loss and against unchanged phase at ordinary, double and triple
speed.
Override a decision to keep the previous phase only after at least
three pace observations, outside a release or an active recovery.
Require a margin over one loss, ordinary speed and double speed.
The triple-speed test must strictly favor a change in jitter.
Keep Tide’s choice when two nonzero jump lengths compete.

### Why we kept the simpler rule

An earlier version reconsidered the jump length on a close vote.
It cut misses on Tide’s 32 rapid clips from 56 to 47. An absolute
margin alone failed on the second part of a one-then-two skip.
Adding a relative margin and allowing only shorter jumps fixed two
examples but still introduced new errors. On a third set of 96 rapid
sequences the total tied Tide at 167, while clean clips dropped from
50 to 49. Two clips improved and two regressed.

Removing the override gives back three corrections on
the initial 32 clips. The `disputed` block of the observations preserves
the rejected shader and executable hashes and all 640 development
records for this decision.

Then the fourth set exposed an ambiguity. On acceleration clip 99,
two hypotheses implied three camera steps. One included a phase change.
Only the other matched the actual projection. Ignoring the second
explanation raised the count from two to seven wrong deliveries.
Comparing both restores Tide’s original two. The `double_only` block
preserves the 192 observations before the triple-speed check. We froze
the rule here and report the **fifth set as the sole holdout**.
This tests generalization to different patches from the same bank.
Testing other games remains open.

Count wrong phase labels from the first affected delivery through
arrival 31. A clean clip has no such errors. Never count an absent
picture as a delivered one. Use equal clip weights for image RMS.

| Test | Clips | Wrong after · Tide → Swell | Clean · Tide → Swell | Image RMS · Tide → Swell |
| --- | ---: | ---: | ---: | ---: |
| Established disruptions | 552 | 364 → 362 | 428 → 429 | 2.60848 → 2.60747 |
| Tide rapid patterns | 32 | 56 → 50 | 16 → 16 | 2.87082 → 2.86150 |
| Additional rapid patterns | 32 | 49 → 49 | 16 → 16 | 3.13960 → 3.13960 |
| Pilot · skips | 96 | 168 → 165 | 47 → 48 | 3.24991 → 3.23849 |
| Pilot · acceleration | 96 | 261 → 261 | 29 → 29 | 3.67075 → 3.67075 |
| Second · skips | 96 | 225 → 225 | 38 → 38 | 3.84169 → 3.84169 |
| Second · acceleration | 96 | 294 → 294 | 20 → 20 | 4.00509 → 4.00509 |
| Third · skips | 96 | 167 → 167 | 50 → 50 | 3.03869 → 3.03869 |
| Third · acceleration | 96 | 235 → 235 | 26 → 26 | 3.48152 → 3.48152 |
| Fourth · skips | 96 | 180 → 180 | 44 → 44 | 3.40292 → 3.40292 |
| Fourth · acceleration | 96 | 240 → 240 | 27 → 27 | 3.45151 → 3.45151 |
| Holdout · skips | 96 | 125 → 125 | 56 → 56 | 3.13622 → 3.13622 |
| Holdout · acceleration | 96 | 248 → 248 | 31 → 31 | 3.70694 → 3.70694 |

On the established clips, Swell clears both wrong deliveries on skip
clip 17. Every other established clip matches Tide.

Tide’s rapid clip 21 improves from seven wrong deliveries to one.
The closer skip on pilot clip 32 improves from three to zero.
Those two clips account for the entire reduction across the 32
Tide clips, 32 additional clips and 960 paired clips. All 480
acceleration controls are byte-identical to Tide.

The holdout matches Tide on every picture and phase stream. Of its
96 rapid-skip clips, 56 stay clean and three end on the wrong phase.
The other 96 clips retain the projection clock. Only 31 stay clean
and 33 end on the wrong phase. The triple-speed check prevents an
additional mistake in an earlier test, but neither version reliably
separates acceleration from missing pictures. The next comparison
should use an independent signal for missed projections where one is
available, with explicit checks for stale or unavailable signals.

The five paired sets use separate patches. Each crosses 32 mosaics
with three skip schedules and the same three camera trajectories with
no skips. The latter keep the ordinary projection clock. Compare the
two members of a pair to check for a false skip on acceleration.
There are 32 independent mosaics in each set, each used six times.

## Reproduce

From the ZeroSR integration directory, use Python 3.11+ and NumPy.
The first command verifies the [observations](evidence/temporal/recurrent-30/swell.json)
and reference data without any game captures or hardware. For a
redraw use the bank and binaries from [Tide](TIDE.md#reproduce),
the same NDK shader tools and new output paths.

```sh
python3 temporal_bench/swell_results.py
python3 temporal_bench/recurrent_swell.py "$out" --tools "$ndk/shader-tools/linux-x86_64"
LIVE_REPLAY=0 ZERO_POST_MOTION=0 REPLAY_DRIVER=0 sh "$out/temporal_bench/build_chain.sh" "$cpp" "$swell"
python3 temporal_bench/swell_results.py --replay "$bank" "$worker" "$balanced" "$tide" "$swell"
```

The redraw covers the full-size motion controls, including both routes
on the added sheets, and every disruption. It checks the stored ratio,
order, spacing and small-pan records against their inputs and controls.
The raw observations contain metrics, phases and hashes. Sintel ©
Blender Foundation, www.sintel.org, CC BY 3.0.

## Native qualification

Offline Turnip compilation for an emulated Adreno 740 reports 24 registers,
four waves and no private loads or stores for all three fragment stages.
Phase instructions increase from 4,428 to 4,567. The full-resolution
stages stay at 4,551 and 4,679. These counts do not predict frame time.

Built against DroidDeck `cc7a51d`, ZeroFG `1e4b887` and NDK
28.2.13676358. The Android source reproduced the scored executable.
All four pinned shaders were linked once. All 116 native route tests
passed. The comparison uses the same reference and 16 shared files
for Tide and Swell, including both DSP architectures. The phase and
quad headers change. Only the trial compositor and its probe differ
in the matched payloads. Independent worker builds can differ at the
byte level, so retain the matched copies for the comparison.

Before promotion, compare both routes under sustained load with and
without generation. Include on-time, late and missing worker replies,
dynamic size changes, scene cuts, overlays, flicker and smooth gradients.
Check presentation, energy, thermal behavior and rollback on hardware.
Preserve the current shipping build. This experiment provides no signed
package or change to the installed application.
