# GPU edits, repeated pictures and changes in exposure

**Keep the existing renderer.** A trial for ambiguous edits improved
the mean error on both possible event timings, but damaged continuous
turns under realistic changes in exposure. None of these experiments
changes the build flags, shaders or timing of any shipped configuration.

## Why the nine edits escaped

The [Station schedule](README.md) samples one frame-12 scene change at
nine spacings. The co-located luma correlations at that event range
from 0.432 to 0.465, already above the 0.30 cut threshold. There is no
dark rim to invoke the letterbox exception. Warping with the computed
flow gives correlations of 0.781–0.810 even across the edit. Only
4.6–16.3% of samples transport both ways within 0.8 coarse pixels and
match luma within 12 levels. The [decision record](edit-results.json)
uses the original GPU integer reductions and verifies each output
against the earlier Station run. The host readback uses software
Vulkan, with the measured dispatch library and a diagnostic device
identity for that selector. It does not measure performance.

## What was tested

A broad rule considers only pairs the original GPU would interpolate.
It requires a fall of 0.20 in co-located luma correlation, mean absolute
change of at least 16 levels, at least a quarter of total change in each
direction and fewer than one in three reciprocal matches outside the
common dark rim. Requiring a previous observation prevents false alarms
on cold starts. This additional test is called `warm` in the receipts.
The proposed output keeps half the warped prediction plus a quarter
of each endpoint. It preserves the hard cut decision and existing HUD
blend. This is an uncertain interpolation, with ghosting risk even
when the numeric scores improve.

The [candidate](edit_shader.py) recompiles and compares seven original
SPIR-V modules before substituting the isolated trial. It reuses one
flow accumulator only after its final consumer in the decision. Each
subsequent insert reads the same flag. The first solve on the next
interval clears it. [Readback](telemetry.py) verifies raw reduction
words, previous correlation and final decisions. [Scoring](edit_actual.py)
requires every changed group to match the proposed rule exactly, every
other image to retain its digest, and every positive to match again in
a second render. The closest host arithmetic comparison rounds after
blending stored bytes. The shader blends before its final quantization,
so its exact measured numbers differ slightly.

### Development and evaluation

All game inputs come from the fixed FG list in the source tree
(`visible/inputs.json`).
The eight `_r1` game recordings form the development split. Twelve
distinct Skyrim and Ace Combat sequences form evaluation. No reserved
upscaler inputs are used. [The recording generator](edit_evidence.py)
pairs each left clip with its next and opposite entries in sorted
order, at gaps of two, three or four. It also repeats each case with a
fixed eighth-width strip down either side. A live warm-up and a live
follow-up surround each splice. Both plausible transition times have
identical inputs. These are generated edits between recordings.

Separate [native Station splices](splice_score.py) use all 12 ordered
pairs of four moving clips, three gaps and two strides, with a real
interval before and after. Their target and nearest-repeat witnesses
are shared with Neuron+. The original nine Station edits, the
additional offsets and these 72 splices remain evaluation cases.

| Schedule | Edits | Existing hard cut | Additional warm | Narrower selection |
| --- | ---: | ---: | ---: | ---: |
| Development games | 96 | 36 | 19 | 18 |
| Disjoint games | 144 | 51 | 17 | 14 |
| Native Station | 9 | 0 | 7 | 3 |
| Station splices | 72 | 0 | 34 | 20 |

These are interval counts. The 19 development changes cover 15
distinct endpoint byte pairs from seven ordered clip pairs. The 17
evaluation changes cover eight endpoint byte pairs from five ordered
clip pairs. None of 480 game warm-ups or follow-ups, 144 Station splice
neighbors, 213 native Station continuous intervals or 400 synthetic
turns triggered the warm test in their original histories. The
[1,786 recording phases](../recordings.json) and [172 post-upscale
phases](../chain.json) matched byte-for-byte under the actual shader.

## What improved and what regressed

The [effect record](edit-effects.json) distinguishes the measured
shader from holds, byte-space blends and the narrower selection.
Values below are RGB mean absolute error over the affected phases.
Early means the scene changed immediately after A. Late means it
changed just before B.

| Changed phases | Original early | Trial early | Original late | Trial late |
| --- | ---: | ---: | ---: | ---: |
| Development, 37 | 23.816 | 21.587 | 22.584 | 20.651 |
| Disjoint games, 33 | 23.103 | 20.534 | 21.408 | 19.154 |
| Station splices, 66 | 25.942 | 24.316 | 26.535 | 23.850 |

For the original seven changed Station pairs the actual 13 targets
improved from 26.698 to 24.137. None of the thirteen lost in severe RGB,
gradient or temporal counts. They still introduced 471,639 new
severe pixels and increased local RGB error on 9,137 tiles. Severe
means a peak channel residual of at least 64. On the 34 affected
Station splices, three individual early groups lost RGB accuracy.
Six disjoint game groups lost severe gradient accuracy early and five
late. The native GPU repeat of B and the Neuron+ nearest repeat with A
at ties provide different answers to the same unobserved event time.

The [offset check](edit_offsets.py) shifts source times across the
same Station event. The current detector missed all 46 additional
crossings and retained all 70 continuous pairs when started cold.
Twenty crossings and 50 continuous pairs had room for one real lead
interval of identical duration. The broad shader changed all 20
crossings and no continuous pair. All 39 affected phases improved or
tied on RGB, severe RGB, temporal and gradient counts. The narrower
rule would retain 12 of the 20. These 46 offsets cover a single edit
and cannot measure how reliably the rule transfers to other scenes.

## Failure controls

[Motion onset](edit_onset.py) presents a genuine turn after an exact
hold and, separately, after a one-pixel horizontal scroll. Selection
uses the 33 continuous intervals where substituting unit prior
correlation in the original readback makes the broad rule possible.
The full renderer then computes both intervals. These are selected
stress cases and give no estimate of natural frequency. On each run
12 pairs changed and 19 of 25 changed phases lost RGB accuracy. Even
a one-pixel lead produced 12 severe RGB losses.

The narrower selection requires either at most 10% reciprocal matches
or an eight-level distribution shift, using existing cut thresholds.
It avoids every one of those 66 cases. An independent lighting change
defeats both selections. On the twelve cases with initial correlation
above 0.30, a linear ramp from unit to 1.5 contrast around code 128
reactivates all twelve. It adds 696,322 severe spatial, 165,026 temporal
and 100,374 directional gradient errors across 25 phases. The separate
+12 brightness ramp also produces 18 individual phase losses in RGB.
These selections filter the actual shader results. No second shader
or timing claim relies on them.

[Color order](edit_hue.py) requires that the frequency of a channel
exceeding another by more than eight levels move by over a quarter
across 96 probes, with shifts in at least three quadrants. It escapes
the original hold, scroll, brightness and contrast counterexamples,
but a linear red/blue balance ramp of 16 levels in opposite directions
breaks it on continuous motion. Seven of twelve intervals change.
All sixteen affected phases lose RGB accuracy and eight lose severe
gradient accuracy. The initial color screen would have retained nine
development edits, eight evaluation edits and ten Station splices.
It would have recovered none of the original nine Station crossings.
No screen justifies the extra color reads or a hardware timing trial.

## Reproduction

Start with the prepared software and Station controls in
[the continuation study](README.md). The shared turn source must
include `challenge.py`, `coast.py`, `coast.cpp` and the Station
`offsets.py` and `splices.py`. Use the same Station packet directory
and separate splice packet directory. The chain directory is the
verified prior RW1/EV4 comparison. The [replay](edit_replay.py)
requires a new external output directory, uses no device, and
writes raw decision logs and image digests there. Run in the
workspace's CPU slot manager with the software ICD only.

```bash
python3 -B edit_replay.py "$WORK" "$EDIT_OUTPUT" "$DD" "$DISPATCH" "$STUDY" "$CAP" "$CACHE" "$STATION" "$SPLICES" "$HISTORY" "$LAYERS" "$CHAIN"
python3 -B ../test_edits.py
```
