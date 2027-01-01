# Merlin · 1 January 2027 UTC

**Research build, opt-in.** Merlin recovers more aligned contrast than
Balanced in the two sharp 1.5× target pans, reduces four-frame error on
both and improves the difficult reverse 702p case. It separates a genuine
loss of three exposures from a matching acceleration on the first
disputed frame in 40 of 48 full-size pairs. [Kestrel](KESTREL.md) gets
29. The most important remaining failures are two clean observations
before a jump, the cost of the shared motion pass and uneven gains away
from the target motion.

Use the existing defaults for play. The observations here are from laptop
replays with camera jitter and temporal history. The integer path uses
the packed reference worker followed by Vulkan display. It cannot establish
mobile NPU latency. Merlin leaves the single-frame scaler, spatial weights,
producer clock and the released Android build alone.

## What the two changes do

1. The [display network](../temporal_bench/merlin_display.py) replaces
   Kestrel’s four-term projection with eight learned terms. The inputs
   include local features, signed travel and source density. The network
   changes its gain continuously with input dimensions. It keeps the
   original six-term correction and seven-code limit before gain. Neither
   the new residual nor the old one enters the next history frame.
2. The [registration pass](../temporal_bench/merlin_registration.py) tests
   alternative phase assignments on the same raw samples with matched
   filtering. The [phase decision](../temporal_bench/merlin_clock.py)
   compares candidate steps with the recent pace, including acceleration
   along the same direction. Short tracks, a second burst and the first
   move after a stationary interval have different amounts of evidence.
   The filter can correct its phase on later observations. A late
   correction always leaves the earlier miss in the score.

## Detail under motion

The GPU and integer paths use the same display network. A sharp sample is
a point sample from a higher resolution image. The target camera moves
(+1.25, −0.50) output pixels per frame and reverses both signs on the
return pan. These are familiar validation views from the same sheet.
Every control uses its original input, target and phase ledger. The
Kestrel frames and per-frame scores must reproduce before comparison
to [the original GPU record](evidence/temporal/recurrent-30/kestrel_vulkan.json).

Aligned contrast is the projection of fine detail onto the target. One
would match the target strength. The final three columns give relative
changes in RMS errors against Kestrel. Negative error changes are better.

| Sharp input | Route | Merlin contrast | vs Balanced | vs Kestrel | Image | Adjacent | Four-frame |
|---|---|---:|---:|---:|---:|---:|---:|
| 720p forward | GPU | 0.43290 | +11.15% | +1.48% | −1.99% | −1.13% | −1.66% |
| 720p forward | Integer | 0.43986 | +9.83% | +1.50% | −2.04% | −1.13% | −1.72% |
| 720p reverse | GPU | 0.45319 | +13.79% | −0.21% | −0.66% | −0.20% | −2.09% |
| 720p reverse | Integer | 0.45974 | +12.27% | −0.25% | −0.66% | −0.19% | −2.08% |
| 702p reverse | GPU | 0.41999 | +6.02% | +1.72% | −1.51% | −0.67% | −2.32% |
| 702p reverse | Integer | 0.42638 | +4.98% | +1.60% | −1.49% | −0.65% | −2.33% |

On those six rows Merlin also lowers fine-detail error against Kestrel
and all four errors against Lark and Balanced. At reverse 720p the display
change alone reproduces the combined result. The clock change alone
reproduces Kestrel. At reverse 702p on GPU the aligned contrast is 0.41287
with Kestrel, 0.41570 with just the new network, 0.41743 with just the
new registration and clock, and 0.41999 together.

### Where it trades detail for stability

* Reverse 738p loses 0.61–0.62% aligned contrast against Kestrel. Adjacent
  and fine errors rise 0.12–0.15%. Four-frame error falls 1.96–2.00%.
  On forward 738p contrast falls 0.14–0.21%.
* On four 720p pans, the RMS of coherent 3 × 3 error in flat areas falls
  0.17–1.03% on the eight route comparisons. Individual tails can still
  grow. The 95th percentile rises 0.175% on the averaged reverse integer
  path. Local high-frequency error on smooth pixels falls about 0.18% on
  the sharp forward pan but grows up to 0.42% on the averaged return.
  [Both tests](../temporal_bench/wren_grain.py) select pixels using
  the target alone. Unaligned texture across the entire sheet is a
  different measurement. No general claim about game grain follows.

### The original six pans

The original group combines the first six sheets before computing
roots or contrast ratios. Pooling the sharp inputs, Merlin gains
0.40–0.41% aligned contrast over Kestrel and 4.69–5.03% over Lark.
It still trails Balanced by 4.82–4.96%. Against Balanced, image error
falls 12.4–12.9% and four-frame error falls 39.3–39.4%. The two
diagonal target pans alone would overstate the recovery across motions.

On the corresponding six averaged pans, aligned contrast gains
0.05–0.07% over Kestrel, with four-frame error down about 0.74%.
Across the wider nine-sheet group only sharp rows 2 and 4 and averaged
row 13 change bytes against Kestrel. Both vertical half-pixel views
match Kestrel exactly. Row 2 loses a little contrast. See the per-pan
results for each horizontal direction, the steeper diagonals and
the two nearby input heights.

## First arrival and sustained recovery

[The full-size test](../temporal_bench/merlin_pairs.py) uses 12 trajectory
groups, two directions and two input footprints. All four projection
phases occur equally often. Each pair has the same target, path, source
tiles and uninterrupted submission labels. Only one side misses three
actual exposures. The other traverses the same distance without losing
a projection. The source images recur from validation. The tile groupings
and trajectories were held back until both the weights and phase logic
were fixed.

The two processing routes produced the same phase labels. Count each pair
once. Both kept requires correct decisions on both sides from the first
disputed sample through frame 31.

| Full-size pairs | Skip correct | Speed correct | Both right | Both kept | Wrong labels across 96 clips |
|---|---:|---:|---:|---:|---:|
| Kestrel | 30 | 40 | 29 | 27 | 86 |
| Merlin | 41 | 43 | 40 | 38 | 55 |

All 96 clips end on the correct phase with both renderers. On the first
disputed GPU picture, skip RMS falls from 7.036 to 6.143 luma codes
and acceleration RMS from 5.837 to 5.607. Integer results move from
7.001 to 6.092 and 5.791 to 5.556. These are pooled image errors,
independent of the label counts.

| Clean steps before event | 1 | 2 | 3 | 4 | 7 | 9 |
|---|---:|---:|---:|---:|---:|---:|
| Kestrel, both right out of eight | 5 | 1 | 5 | 6 | 6 | 6 |
| Merlin, both right out of eight | 8 | 1 | 7 | 8 | 8 | 8 |

The two-step group accounts for seven of Merlin’s eight missed pairs.
Pairs 4, 5, 7, 28, 29 and 30 miss the actual skip. Pair 31 instead
mistakes acceleration. Pair 32 misses both sides after three steps.
Each length has only two distinct base trajectories. Direction, phase
and speed vary with the group. The counts identify a reproduction case
without isolating the effect of history length.

### Short clips

[The second panel](../temporal_bench/merlin_starts.py) uses 144 groups
of 12 validation tiles at 256 × 192 input, 13 disruptions per group and
software Vulkan with the integer worker. The 1,872 clips reuse the
validation images. Prefix hashes check that the same inputs, including
worker replies, give the same displayed frames up to the point when the
two paths diverge.

Each row has 144 trials per renderer. Wrong labels includes every
scored frame, even errors before the event. First correct counts the
decision at the event itself. For a second triple, this is the second
arrival after three more missing exposures, three frames after the
first burst.

| Short test | First correct · Kestrel → Merlin | Wrong labels · Kestrel → Merlin | Ended wrong · Kestrel → Merlin |
|---|---:|---:|---:|
| No disruption | 139 → 143 | 30 → 11 | 0 → 0 |
| Three skipped | 69 → 136 | 196 → 30 | 3 → 0 |
| Matching speedup | 106 → 139 | 120 → 24 | 2 → 0 |
| Second triple | 68 → 129 | 374 → 67 | 18 → 3 |
| Two skipped | 100 → 129 | 126 → 40 | 0 → 0 |
| Matching double speed control | 107 → 136 | 147 → 51 | 1 → 1 |
| One skipped | 101 → 131 | 102 → 27 | 1 → 0 |
| Fractional acceleration | 101 → 134 | 143 → 46 | 0 → 1 |
| Three repeats and catch-up | 137 → 138 | 71 → 43 | 3 → 2 |
| Three skipped while still | 144 → 144 | 16 → 16 | 1 → 1 |
| Speedup from rest | 140 → 144 | 20 → 4 | 0 → 1 |

Correct decisions on both a triple and its speed control rise from
58 to 133. Both stay right through the end in 58 to 131 pairs.
Compare the second triple to the same pan with only one burst. The
number getting both right on the disputed picture rises from
67 to 129, with uninterrupted success rising from 65 to 127.

A skip exactly at motion onset has a special control. A continuous camera
can submit the same pixels at the same positions on that first move.
No image-only clock can distinguish that pair then. Both renderers keep
the continuous label on all 144 pairs. Score the first distinguishable
image separately from the first arrival. A producer sequence, when
available, avoids this ambiguity.

On that next observation, the number of pairs with both decisions
correct goes from 0 to 131. Both paths remain correct through
frame 31 in 0 to 125 pairs.

Three repeat-burst clips still end wrong. There are also two new
last-frame misses, one on a fractional speed change and one on a
speedup from rest. Across the second-burst panel the pooled RMS
from the second jump onward falls from 6.295 to 5.140 luma levels.

## Cost and release status

[Compiler records and program identities](evidence/temporal/recurrent-30/merlin.json)
bind the offline Adreno 740 Turnip statistics to each fragment module.
The display passes are alternatives. Static counts include instructions
on paths that may never run together.

| Stage | Kestrel instructions | Merlin instructions | Registers | Waves per core |
|---|---:|---:|---:|---:|
| Shared tally | 3,488 | 5,455 | 16 → 24 | 6 → 4 |
| Phase | 5,049 | 5,544 | 24 → 24 | 4 → 4 |
| Display and history | 5,840 | 6,349 | 24 → 24 | 4 → 4 |
| Display only | 5,916 | 6,386 | 24 → 24 | 4 → 4 |

There are no reported spills or reloads. The tally’s occupancy loss needs
a mobile timing check alongside whole-frame cost. Before a default change,
repeat on independent game motion, test the 738p return, verify the
physical GPU and NPU routes under load and check the original patches for
visible grain. The native comparison uses the same reference workers on both sides.
Only the compositor and GPU probe differ among the 20 paired files.
The fresh Hexagon compiles themselves differ from the reference workers.
No signed build or device result is part of this experiment.

## Reproduce the evidence

From the ZeroSR source directory, use Python 3.11 or later and NumPy.
The score check needs neither a device nor the source images. It verifies
the four records, recomputes decisions against the intended exposure
schedule, checks both routes against the control and reports errors from
the first disputed sample. For a second burst, the disputed sample is
three frames after the initial jump.

```sh
b=temporal_bench
python3 "$b/merlin_results.py" --quiet
python3 "$b/merlin_results.py"
```

The [record index](evidence/temporal/recurrent-30/merlin.json) points
to [short clips](evidence/temporal/recurrent-30/merlin_short.json),
[full-size pairs](evidence/temporal/recurrent-30/merlin_pairs.json),
[detail](evidence/temporal/recurrent-30/merlin_detail.json) and
[grain](evidence/temporal/recurrent-30/merlin_grain.json) by digest.
No source pictures are included. The four counts per paired check are
first side correct, second side correct, both correct, and both correct
through the end. Full-size rows use zero-based indices from
[the Kestrel Vulkan test](../temporal_bench/kestrel_vulkan.py) for detail
and 0–47 for recovery. Short rows use 0–143. The six detail values are
image RMS, adjacent RMS, four-frame RMS, high-frequency RMS, aligned
contrast and unaligned texture RMS.

### Rebuild and replay

Use the [Kestrel build environment](KESTREL.md#rebuild-and-replay) and
absolute paths. The short panel uses the ordinary readback on software
Vulkan. The three RTX panels use the cached readback on NVIDIA
620.85.02. Choose the corresponding driver before running each section.
Use an executable temporary directory for the Vulkan driver check.
The `clock` control was built only with cached readback.

```sh
set -e
export REPLAY_DRIVER=0 LIVE_REPLAY=0 ZERO_POST_MOTION=0
b=temporal_bench
for arm in kestrel merlin display clock; do
    src="$work/$arm-src"
    script=merlin
    if [ "$arm" = kestrel ]; then script=kestrel; fi
    python3 "$b/recurrent_$script.py" "$src" --tools "$tools" --variant "$arm"
    if [ "$arm" != clock ]; then
        ZERO_REPLAY_CACHED=0 sh "$src/temporal_bench/build_chain.sh" "$cpp" "$work/$arm"
    fi
    ZERO_REPLAY_CACHED=1 sh "$src/temporal_bench/build_chain.sh" "$cpp" "$work/$arm-rtx"
done
LP_NUM_THREADS=1 python3 "$b/merlin_replay.py" "$bank" "$worker" short 0 second-triple \
    --kestrel "$work/kestrel" --merlin "$work/merlin"
```

On the recorded NVIDIA driver, these commands exercise the difficult
two-step pair, the split test at reverse 702p and a smooth-area check.

```sh
for side in triple triple-speed; do
    python3 "$b/merlin_replay.py" "$bank" "$worker" pairs 4 "$side" \
        --kestrel "$work/kestrel-rtx" --merlin "$work/merlin-rtx"
done
python3 "$b/merlin_replay.py" "$bank" "$worker" detail 51 \
    --kestrel "$work/kestrel-rtx" --merlin "$work/merlin-rtx" \
    --clock "$work/clock-rtx" --display "$work/display-rtx"
python3 "$b/merlin_replay.py" "$bank" "$worker" grain 31 \
    --kestrel "$work/kestrel-rtx" --merlin "$work/merlin-rtx"
```

Pass both component builds only for detail rows 4, 22 and 51. The
`--allow-rebuilt` switch logs a different executable identity and still
requires the recorded replay results. Different driver versions may
round differently.

### Refit the projection

Use the training split of the same bank and the software driver. The
fit uses 48 reference captures across four sheets, two directions, two
footprints and three sizes. Forty further fractional trajectories enter
the fit. Each update takes twelve reference and twelve extra samples.
The published projection uses 2,300 optimizer steps, CUDA and TF32.
A CPU refit is supported, with no promise of identical rounding.

```sh
python3 "$b/merlin_probe.py" stage "$work/probe-src" --tools "$tools"
ZERO_REPLAY_CACHED=0 sh "$work/probe-src/temporal_bench/build_chain.sh" "$cpp" "$work/probe"
python3 "$b/merlin_probe.py" capture "$bank" "$work/probe" "$worker" "$work/captures"
python3 "$b/merlin_train.py" "$work/captures" "$work/new-fit.json" --device cuda
```

Keep a new fit separate from the [frozen coefficients](../temporal_bench/merlin_fit.json).
Changing weights requires a new build and new validation.
