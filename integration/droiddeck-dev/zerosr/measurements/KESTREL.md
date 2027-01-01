# Kestrel · 1 January 2027 UTC

[Merlin follow-up](MERLIN.md) compares a wider display projection and
new phase decisions on the same Vulkan controls and fresh trajectories.

**Keep Kestrel opt-in.** In controlled motion, the new network restores
more target-aligned detail than Balanced in both directions at 1.5×.
Image error, adjacent-frame error, four-frame error and fine-detail error
also fall against Lark, including the reverse 702p pan. On the recorded
games Kestrel often reproduces Balanced's output exactly. A camera
translation and a scene containing several motions give different
opportunities to use this network.

[Compare Lark](LARK.md) · [Rebuild and replay](#rebuild-and-replay) ·
[Refit the network](#refit-the-display-network)

## What changed

* **Learned detail.** The [display network](../temporal_bench/kestrel_display.py)
  reads four aligned samples, the difference between two interpolation
  methods, subpixel position, local range and signed motion. A horizontal
  interpolation isolates blur along one axis. Six products of signed
  signals and rectified context predict a correction. Oblique motion adds
  direction-dependent terms. A second projection of rank four uses
  source density and signed horizontal travel. The correction fades in
  continuously with scale. Its seven-code cap applies before the final
  gain and confidence gate. Only displayed luma receives the residual.
* **History.** On a coherent pan the temporal filter retains more of the
  reprojected history. It also restores some high-frequency contrast from the
  current sample. The strength varies with agreement, direction and local
  range. The displayed neural correction never feeds this filter.
  Turning off either branch keeps the same phase and camera observations.
* **Skipped pictures.** The [shared motion pass](../temporal_bench/kestrel_window.py)
  compares raw exposures at ages zero, one and five. Ages one and five
  normally have the same projection. Their displacement estimates the
  incoming pace independently of the four possible labels for the new
  picture. The clock checks a phase loss against acceleration, including
  motion almost parallel to a phase change. The source ring must cover
  all six arrivals with a valid projection history. A usable producer
  sequence takes precedence over image inference.

The comparison uses the same scale-conditioned spatial weights as Lark.
GPU means the shader path. Integer means the host reference worker
with packed replies followed by Vulkan reconstruction. They share the
display network. Neither path measures physical NPU throughput. Full
means the original Lab 13 Full control unless a matched decoder is specified.

## Is the detail back?

For these three pans, yes. Each row starts with four measurements of
contrast against the target. A value of one would reproduce the target's
fine contrast. The last three columns show relative changes for Kestrel.
Lower error is better. The network-off run keeps Kestrel's history
and phase code. The reference camera moves 1.25 pixels horizontally
and −0.5 vertically per frame, then reverses both signs in the reverse
tests. Each replay starts from rest. All three pans here use sharp
samples from the same source sheet.

### Software Vulkan

| Pan | Path | Lark | Balanced | Network off | Kestrel | Contrast vs Balanced | RMS vs Balanced | RMS vs Full |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| 720p forward | GPU | 0.3638 | 0.3903 | 0.3724 | 0.4309 | +10.41% | -19.95% | -33.58% |
| 720p forward | Integer | 0.3727 | 0.4013 | 0.3808 | 0.4377 | +9.06% | -20.05% | -34.11% |
| 720p reverse | GPU | 0.3916 | 0.3991 | 0.4151 | 0.4555 | +14.15% | -20.23% | -20.99% |
| 720p reverse | Integer | 0.4019 | 0.4102 | 0.4241 | 0.4622 | +12.68% | -20.32% | -21.54% |
| 702p reverse | GPU | 0.3630 | 0.3959 | 0.3812 | 0.4157 | +5.00% | -16.18% | -18.68% |
| 702p reverse | Integer | 0.3741 | 0.4060 | 0.3898 | 0.4224 | +4.03% | -16.18% | -19.19% |

Here are the **errors against Lark** on those same frames. Adjacent
error compares aligned changes on consecutive pictures. Cycle error
uses the same sampling position four arrivals later. Fine error uses a
Laplacian. Residual is the part of that error orthogonal to the target
detail. It helps catch sharpening that adds unrelated texture.

| Pan | Path | RMS | Adjacent | Cycle | Fine | Residual |
|---|---|---:|---:|---:|---:|---:|
| 720p forward | GPU | -12.50% | -5.93% | -10.42% | -8.44% | -2.86% |
| 720p forward | Integer | -12.62% | -5.86% | -10.17% | -8.35% | -3.27% |
| 720p reverse | GPU | -10.75% | -9.20% | -9.22% | -8.35% | -2.54% |
| 720p reverse | Integer | -10.71% | -9.04% | -9.11% | -8.11% | -3.05% |
| 702p reverse | GPU | -20.77% | -29.70% | -45.28% | -14.04% | -25.69% |
| 702p reverse | Integer | -20.67% | -29.27% | -45.10% | -14.05% | -26.15% |

### Laptop Vulkan

The [second driver](../temporal_bench/kestrel_vulkan.py) ran identical
inputs. Read each percentage relative to a control on that machine.
Filtered samples can round differently across drivers.

| Pan | Path | Lark | Balanced | Network off | Kestrel | Contrast vs Balanced | RMS vs Balanced | RMS vs Full |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| 720p forward | GPU | 0.3637 | 0.3895 | 0.3694 | 0.4266 | +9.52% | -19.43% | -33.11% |
| 720p forward | Integer | 0.3727 | 0.4005 | 0.3777 | 0.4334 | +8.21% | -19.52% | -33.63% |
| 720p reverse | GPU | 0.3895 | 0.3983 | 0.4136 | 0.4541 | +14.03% | -20.24% | -21.03% |
| 720p reverse | Integer | 0.3998 | 0.4095 | 0.4227 | 0.4609 | +12.55% | -20.34% | -21.61% |
| 702p reverse | GPU | 0.3673 | 0.3961 | 0.3796 | 0.4129 | +4.23% | -15.86% | -18.44% |
| 702p reverse | Integer | 0.3784 | 0.4062 | 0.3883 | 0.4197 | +3.32% | -15.86% | -18.96% |

Full chose a wrong phase twice on the forward sharp 720p pan on both
drivers. It stayed on the correct phase on the two reverse examples.
The comparison with Full includes those clock decisions.

### What if Full already knows the phase?

A second software build of Lab 13 Full assumes the true four-phase
sequence on uninterrupted pans. Each build uses the same pixels and
the original decoder. Rebuilding the unmodified control reproduced
the original executable and the output pictures. The change leaves
all six reverse sequences and the sharp forward 738p pictures
byte-identical. It changes the remaining five forward sequences.

On forward sharp 720p, giving Full that information lowers its RMS
error from 4.835 to 3.991. Kestrel still reaches 3.212 on GPU and
3.186 on the integer route, about **20% lower**. Its RMS is lower on
both routes in all twelve comparisons. This control separates the
benefit of reconstructing the picture from the benefit of detecting
the phase. It is valid only for the uninterrupted schedule.

### How much does the network contribute?

Holding the rest of Kestrel fixed, removing the display network changes
the output in all 24 software comparisons, including the four with
averaged input. The network lowers RMS by 4.95%, adjacent error by
3.26% and fine error by 4.12% on average. Aligned contrast rises by
8.63%. Four-frame error **rises by 0.84%**, which is why the history
change matters. In a second comparison, enabling the new retention
rule lowers four-frame error by 4.51% on the 22 changed outputs.
These are averages of paired percentage changes. The two effects
interact. Comparing the combined version to Lark lowers all four
errors on all 24 outputs with identical phase decisions.

### Dependence on the source image

Nine sheets each cover twelve pans on both paths. This includes the
primary sheet. Percentages below pool the squared errors and contrast
terms before computing ratios. Each loss counts one sheet and route
where at least one of the four errors rose against Lark.

| Height | Direction | Sampling | Image vs Lark | Cycle vs Lark | Residual vs Lark | Contrast vs Balanced | New losses |
|---:|---|---|---:|---:|---:|---:|---:|
| 702 | Forward | Sharp | -12.56% | -15.00% | -8.14% | +0.89% | 2 / 18 |
| 702 | Reverse | Sharp | -15.55% | -19.15% | -9.79% | +0.89% | 0 / 18 |
| 702 | Forward | Averaged | -4.85% | -7.74% | -5.90% | +5.73% | 8 / 18 |
| 702 | Reverse | Averaged | -4.30% | -12.56% | -6.78% | +8.48% | 0 / 18 |
| 720 | Forward | Sharp | -13.46% | -17.37% | -9.25% | +8.24% | 0 / 18 |
| 720 | Reverse | Sharp | -8.64% | -8.19% | -3.23% | +8.61% | 0 / 18 |
| 720 | Forward | Averaged | -3.97% | -14.21% | -8.46% | +6.86% | 0 / 18 |
| 720 | Reverse | Averaged | -3.32% | -13.09% | -7.45% | +10.69% | 0 / 18 |
| 738 | Forward | Sharp | -13.29% | -13.95% | -8.63% | +3.26% | 2 / 18 |
| 738 | Reverse | Sharp | -12.27% | -13.00% | -5.84% | +3.88% | 0 / 18 |
| 738 | Forward | Averaged | -4.48% | -10.86% | -8.17% | +5.98% | 0 / 18 |
| 738 | Reverse | Averaged | -3.88% | -10.69% | -7.03% | +8.01% | 0 / 18 |

At **720p sharp**, more aligned contrast than Balanced survives
on every single sheet and route, in both directions. Excluding any
one sheet still leaves over 7.6% more on the pooled remainder.
At **702p sharp reverse**, the small pooled contrast lead includes
ten individual losses in eighteen comparisons. The largest is 3.97%.
The reversal of the earlier motion error is much more consistent.

Every one of the 216 comparisons lowers all four errors against
Balanced and Full. Against Lark, the twelve losses are all in
four-frame error on forward pans. The largest increase is 2.75% on
averaged 702p input. One sharp 738p comparison also raises residual
texture by 0.82%. Pooled figures alone hide those exceptions.

### Other velocities and render sizes

The [eighth-pixel tests](../temporal_bench/kestrel_motion.py) change
both velocity components and the mix of patches. The input and jitter
return to the same fractional position after eight frames. These are
the 48 pans kept separate from the first 16 development pans. Each
percentage is the mean of 24 individual changes from Lark. The last
column counts pans where any of the four errors rises. For contrast a
positive change means more target-aligned detail.

| Input | Path | Image | Adjacent | Eight frames | Fine | Contrast | Losses / 24 |
|---|---|---:|---:|---:|---:|---:|---:|
| Sharp | GPU | -3.91% | -1.88% | -2.59% | -2.79% | +4.24% | 15 |
| Sharp | Integer | -3.93% | -1.83% | -2.51% | -2.77% | +4.13% | 14 |
| Averaged | GPU | -0.09% | +0.78% | +0.21% | -0.25% | -0.62% | 15 |
| Averaged | Integer | -0.03% | +0.83% | +0.26% | -0.19% | -0.87% | 15 |

One averaged 720p pan of (+0.625, +1.125) pixels per frame raises
integer eight-frame RMS from 1.767 to 2.043, **15.6%**. The GPU increase
is 15.1%. The phase clock is correct. A sharp reverse pan of
(−1.375, +0.5) raises eight-frame RMS by 7.2–7.6% despite lower image
error. Relative to Balanced, three sharp and six averaged pans per
route lose at least one error comparison.

A [separate sweep](../temporal_bench/kestrel_sweep.py) keeps velocity
fixed at ±(1.25, −0.5) and varies height from 675 to 765. Out of 136
comparisons across the two routes, one loses on any of the four errors
against Lark. The forward averaged 733p GPU pan has 0.33% more
four-frame error. Kestrel removes two wrong phase decisions in the
sharp reverse 733p pan. It retains Lark's three wrong decisions in each
of the averaged reverse 711p and sharp reverse 747p pans. Balanced keeps
the right phase on both. Four-frame error rises by as much as 84% against
Balanced on the former. In this sweep 33 comparisons lose at least one
error measure to Balanced. Those include inputs near the ends of the
scale range where the learned correction fades out.

## What happens without jitter?

These are separate renders with centred sampling and no history. A single
frame taken from the recorded jittered sequence still contains a camera
offset. It cannot answer this question. The centred runs reuse the same
underlying motion and target images as the temporal tests.

| 720p input | Lab 13 Full | Full with R8 filter | GPU | Integer |
|---|---:|---:|---:|---:|
| Sharp, either direction | 4.718 | 4.641 | 4.868 | 4.803 |
| Averaged, either direction | 3.795 | 3.850 | 3.727 | 3.669 |

The values are RMS error. Both newer paths still trail Full on sharp
720p. Both beat Full on averaged inputs in both directions at 702p,
720p and 738p. Balanced, Lark and Kestrel produce identical centred
pictures on each respective path throughout these twelve tests.
Two slider settings give the same Full pictures, and two independent
feature fetches give the same Full pictures through the R8 filter.
Improving the temporal network alone cannot close this single-frame gap.

## What changed on recorded games?

The [camera replay](../temporal_bench/kestrel_camera.py) uses 23 pictures
per recording, with the last eight measured. The recordings already
include jitter. No native 1080p target exists for these games. This
table measures how well the reconstructed picture predicts the next
observed sample under Lanczos readback. Each recording gets equal
weight. Lower is better.

| Game | Recordings | Full | Lark GPU | Kestrel GPU | Lark integer | Kestrel integer |
|---|---:|---:|---:|---:|---:|---:|
| Ace Combat 7 | 8 | 4.745 | 5.159 | 4.391 | 5.172 | 4.386 |
| Skyrim | 13 | 3.791 | 3.227 | 3.227 | 3.210 | 3.210 |
| All | 21 | 4.155 | 3.963 | 3.670 | 3.957 | 3.658 |

All 13 Skyrim outputs match Lark on each path. Kestrel matches
Balanced on 15 of 21 recordings on each path. Against Balanced the
largest increase in next-sample error on any clip is under 0.003.
Against Lark the worst increase on the separate hold check is 0.216.
A predictable next sample can still come from an objectionable grid.

### The two reported Ace Combat 7 patches

The windows were chosen after looking at the earlier comparison.
For each of eight 1.5× pictures we remove the four-neighbour mean,
then group the remaining luma by position in a three-by-three cell.
The RMS of those cell averages measures repeating structure. Local
high-pass RMS includes real detail and noise. Both measures are in
8-bit luma levels.

| Window, integer replay | Grid, Full | Grid, Lark | Grid, Kestrel | High pass, Full | High pass, Lark | High pass, Kestrel |
|---|---:|---:|---:|---:|---:|---:|
| Canopy | 0.516 | 0.479 | 0.066 | 1.297 | 0.961 | 0.810 |
| Sky | 0.025 | 0.024 | 0.023 | 0.800 | 0.684 | 0.684 |

The eight-picture canopy result is driven by changes across frames.
On picture five alone the grid score actually rises from 0.069 for
Lark to 0.075 for Kestrel, which matches Balanced. In the sky there
is little difference from Lark. These are jittered comparisons
throughout. Comparing a single frame on the left with a temporal
result on the right changes two variables.

## What if the render size changes during a pan?

The resize test keeps one renderer alive and scores the last twelve
displays of each move. The stream test also sends precomputed packets to the
running host compositor. All deltas use the same policy with Lark as the
reference. On reverse 702p the motion gain survives all four ways of
supplying corrections.

| Reverse 702p after resize | Image | Adjacent | Cycle | Fine | Contrast |
|---|---:|---:|---:|---:|---:|
| GPU | −13.05% | −6.17% | −7.22% | −7.67% | +17.93% |
| No worker replies | −15.00% | −6.90% | −2.18% | −8.80% | +27.61% |
| Ready worker replies | −14.03% | −6.75% | −5.93% | −8.03% | +18.35% |
| Mixed worker replies | −14.43% | −6.89% | −6.19% | −8.35% | +21.48% |

Of 24 comparisons across all six moves and four policies, 23 lower
all four errors. The exception is **forward 738p with no replies**.
Four-frame error increases 1.87% while image, adjacent and fine
errors fall 7.67%, 2.56% and 6.74%. Both the ready and mixed streams
lower all four errors on every move. These tests control which packets
are available. They give no estimate of real worker latency.

## Genuine missed arrivals

The camera advances by four ticks in both runs of a triple pair.
One run drops three pictures, so its projection clock also advances by
four ticks. The other accelerates without losing a picture, so its clock
advances by one. The renderer receives consecutive labels in both cases.
Treating every large move as a loss would score well on one side of
that test. **Both** counts the pairs in which the first decision is right
on each side. **Kept** requires both clocks to stay right through the end.
The last two columns cover both runs per pair, including the lead-in.

The [full-size test](../temporal_bench/kestrel_arrivals.py) uses 16
development cases and 48 held-out combinations of pan, direction and
input footprint. The latter use new trajectories and arrangements of
the same validation material. They do not establish generalization to
new games. Both GPU and integer routes make the same decisions within
each driver.

| 48 held-out pairs | Triple on arrival | Acceleration on arrival | Both | Kept | Wrong labels | Wrong at end |
|---|---:|---:|---:|---:|---:|---:|
| Software · Lark | 8 | 33 | 7 | 6 | 149 | 12 |
| Software · Kestrel | 31 | 47 | 31 | 30 | 37 | 2 |
| RTX · Lark | 7 | 32 | 6 | 5 | 153 | 12 |
| RTX · Kestrel | 32 | 47 | 32 | 31 | 37 | 2 |

On the software driver, 36 of 48 Kestrel triples have the right
label on the next picture, compared with 16 for Lark. Pooled image RMS
over the affected part of the triple clips falls from 6.187 to 5.286 on
the integer route. At two missing pictures, skip recognition rises from
35 to 40 of 48, matched acceleration from 38 to 45 and the intermediate
speed control from 34 to 43. The two final triple errors remain a
release concern.

### Which picture can tell the clocks apart?

On the 16 development pairs, the literal first triple score goes
from 3 to 14. In two of these cases, the triple and a **three-tick
acceleration** have byte-identical input pictures and labels up to
and including that arrival. They demand different decisions. The
following picture separates them. Kestrel gets one of those two right
on that next picture, bringing the software score to 15 of 16 at the
first distinguishable input. It gets both three-tick accelerations right
on arrival. None of the 48 held-out triples shares such a prefix with
another schedule in its panel. A missed decision there counts in full.
Testing identical prefixes within these five schedules cannot prove
that every possible camera trajectory is distinguishable.

### Patch regressions

Across the 2,804 inherited disruption clips, Kestrel corrects 423
Lark errors and introduces none. Total errors fall from 4,856 to 4,433,
first misses from 679 to 517 and clips ending wrong from 238 to 231.
Only 167 output sequences change. Pooled image RMS falls from 3.052
to 2.982. This is a regression panel used throughout development.

The [new panel](../temporal_bench/kestrel_control.py) samples 960
patches outside the earlier disruption bank. It includes 20 directions
with their reversals, both input footprints and five events per case.
These 400 software replays use the integer route.

| 80 pairs | Triple on arrival | Acceleration on arrival | Both | Kept | Double on arrival | Double pairs kept |
|---|---:|---:|---:|---:|---:|---:|
| Lark | 29 | 58 | 19 | 18 | 53 | 33 |
| Kestrel | 48 | 66 | 44 | 41 | 52 | 33 |

Four pairs already have a Lark error before the jump. On the remaining
76, Kestrel gets 43 triple pairs right immediately and keeps 40. Lark
gets 18 and keeps 17. Over **all** 400 clips there are 85 corrected votes
and six new errors. One new error is on a triple, two on matched
accelerations, one on a double and two on intermediate accelerations.
No new error precedes the event and every clip finishes correctly.
The double-skip RMS goes up from 2.431 to 2.437 despite a drop in
overall RMS from 2.636 to 2.542. Keep the lost double and the late
corrections visible in release testing.

### When the pan starts with the clip

The [startup sequences](../temporal_bench/kestrel_arrivals.py) begin
moving before the clock locks. The interruption comes at frame 10–13.
Eight development cases include two shifted crops. Four further cases
change sheet and velocity. Software Vulkan runs eight schedules per
case, including an uninterrupted pan. The laptop Vulkan check repeats
the triple and its matched acceleration. Each row below covers the
twelve pairs. Wrong labels include the lead-in. Kept requires correct
decisions in both clips from the event to the end.

| Moving start | Triple on arrival | Acceleration on arrival | Both | Kept | Wrong labels | Wrong at end |
|---|---:|---:|---:|---:|---:|---:|
| Software · Lark | 3 | 9 | 2 | 1 | 51 | 1 |
| Software · Kestrel | 12 | 12 | 12 | 9 | 9 | 1 |
| RTX · Lark | 3 | 9 | 2 | 1 | 49 | 1 |
| RTX · Kestrel | 12 | 12 | 12 | 10 | 6 | 0 |

The first decision can be right and a later decision wrong. Even the
uninterrupted startup control has five wrong labels with Kestrel on
software Vulkan, down from 28. For late events the clip may include
only two affected pictures. The command-line report gives each clip
equal weight in its mean squared error before taking the root. A pooled
frame score gives longer tails more weight.

## What it costs

The offline Turnip compiler with the Adreno 740 device model reports
the following. The counts include instructions on paths that need not
execute together. The two display entries are alternative passes.

| Fragment program | Lark instructions | Kestrel instructions | Lark registers → Kestrel | Waves per core |
|---|---:|---:|---:|---:|
| Shared tally | 169 | 3,488 | 16 → 16 | 6 → 6 |
| Phase | 5,111 | 5,049 | 24 → 24 | 4 → 4 |
| Display with history update | 4,670 | 5,840 | 24 → 24 | 4 → 4 |
| Display only | 4,631 | 5,916 | 37 → 24 | 2 → 4 |

No spill or reload instructions were reported. The display paths gain
25% and 28% in static length. Lower register use on the second path
leaves more room to schedule work, but says little about elapsed time.
The phase instruction count alone misses the added work in the shared
tally. The new solver runs in a few lanes there. Its cost does not
scale like that of a full-screen display pass.

The [instrumented replays](../temporal_bench/kestrel_cost.py) count
texture calls at selected sites. Each replay contributes 25 frames.
The phase column counts changes and matches per ordinary clock
invocation. The shared column counts additional camera and registration
calls **once per frame** across the tally lanes. These columns have
different units and should not be added. Neither includes all texture
accesses in the renderer.

| Test | Frames | Lark phase | Kestrel phase | Kestrel shared |
|---|---:|---:|---:|---:|
| Patch | 4,000 | 29.20 | 28.36 | 553.61 |
| Full frame | 200 | 30.74 | 34.34 | 573.10 |
| Early motion | 400 | 25.34 | 24.55 | 901.79 |

The records pin the compiled shaders and compare instrumented images
and label sequences against ordinary replays. The offline model and
both host Vulkan runs leave mobile frame time, sustained power and
integer worker deadlines unqualified. Measure those on the complete
pipeline before choosing a new default.

## Reproduce the evidence

Run from the ZeroSR directory inside the [DroidDeck integration](../README.md).
For a quick check, use Python and NumPy. The first command checks the
source and scores, including the prior comparisons. The second checks the
separate hardware Vulkan results against the same inputs. Neither command
runs a renderer. The tests exercise both the acceptance conditions and
malformed records.

```sh
set -e
b=temporal_bench
python3 "$b/kestrel_results.py" --quiet
python3 "$b/kestrel_vulkan.py"
python3 -m unittest discover -s "$b" -p 'test_kestrel*.py'
```

The five records contain [motion and skip results](evidence/temporal/recurrent-30/kestrel.json),
the [second Vulkan driver](evidence/temporal/recurrent-30/kestrel_vulkan.json),
[recorded game measurements](evidence/temporal/recurrent-30/kestrel_camera.json),
[continuous resizing](evidence/temporal/recurrent-30/kestrel_resize.json)
and [mixed worker replies](evidence/temporal/recurrent-30/kestrel_stream.json).
They contain no game pictures. The camera replay needs the original private
captures and cannot be recreated from these records alone.

### Rebuild and replay

Start with the [Lark setup](LARK.md#reproduce). Keep the same compiler,
reference integer worker, validation bank and software Vulkan driver.
Use absolute paths for `bank`, `cpp`, `tools`, `worker` and the existing
`lark`, `balanced` and `full` executables. Set `work` to a fresh,
executable scratch directory. This lab uses four camera projections
and excludes the optional post-motion pass.

```sh
set -e
export REPLAY_DRIVER=0 LIVE_REPLAY=0 ZERO_POST_MOTION=0
b=temporal_bench
for arm in kestrel no-network no-retention; do
    src="$work/$arm-src"
    python3 "$b/recurrent_kestrel.py" "$src" --tools "$tools" --variant "$arm"
    sh "$src/temporal_bench/build_chain.sh" "$cpp" "$work/$arm"
done
python3 "$b/kestrel_results.py" --quiet --check-training "$bank"
python3 "$b/kestrel_replay.py" detail "$bank" "$worker" \
    --full "$full" --no-network "$work/no-network" --no-retention "$work/no-retention"
python3 "$b/kestrel_replay.py" sweep "$bank" "$worker" --only 28 \
    --balanced "$balanced" --lark "$lark" --kestrel "$work/kestrel"
for panel in patches packets arrivals early; do
    python3 "$b/kestrel_replay.py" "$panel" "$bank" "$worker" \
        --lark "$lark" --kestrel "$work/kestrel"
done
```

Sweep rows 28 and 29 are the two sharp 720p directions. Row 13 is the
sharp 702p reverse pan. Drop `--only` for all 68 rows. Use `--shard 0 3`,
`--shard 1 3` and `--shard 2 3` to partition long panels. Legacy and
grain always run as a whole. The detail panel repeats the extra control
renders. It reuses the unmodified reference scores from the earlier
measurements. See [the panel list](../temporal_bench/kestrel_replay.py)
for the inputs to each replay. A changed program hash stops the run by
default. With `--allow-rebuilt`, the program prints the changed hashes
and still requires the same pictures, phase decisions and errors.

Only repeat the hardware records with the recorded driver and device
selected. Select that Vulkan ICD explicitly before running this command.
The replay builds a small [driver check](../temporal_bench/kestrel_driver.c)
with `cc` and the Vulkan headers and loader in an executable temporary
directory. Expose exactly one device. The name, driver ID and driver
version must match the measurement.
Use the same programs. Pixel equality across different drivers is not a
condition of the experiment.

```sh
python3 "$b/kestrel_vulkan.py" --repeat pan --bank "$bank" --worker "$worker" \
    --balanced "$balanced" --lark "$lark" --full "$full" --kestrel "$work/kestrel" \
    --no-network "$work/no-network" --no-retention "$work/no-retention"
for panel in arrivals early; do
    python3 "$b/kestrel_vulkan.py" --repeat "$panel" --bank "$bank" \
        --worker "$worker" --lark "$lark" --kestrel "$work/kestrel"
done
```

For the uninterrupted phase control, point `lab13` and `lab13_cpp`
at the archived Full source and its matching C++ build tree.
The builder verifies the unaltered phase shader and the original
executable before changing the clock. It checks the new hashes too.
This step requires the historical sources.

```sh
python3 "$b/kestrel_known.py" build "$lab13" "$lab13_cpp" "$tools" "$work/full-known"
python3 "$b/kestrel_known.py" replay "$bank" "$worker" "$work/full-known" --only 28
```

The known-phase replay uses sweep indices. The centred `singles`
panel uses positions in the twelve-row subset. Positions 4 and 5 are
sharp 720p forward and reverse. Supply the two archived Full controls
as `--full_matched` and `--full_direct` alongside the original Full,
Balanced, Lark and Kestrel executables.

### Refit the display network

The two capture builds record aligned samples from the **training**
partition. Collect with the original software Vulkan driver. The stored
fits use CUDA with TF32 matrix multiplication where specified by the
training scripts. Compare the learned coefficients and capture identities.
A different platform may produce different weights.

```sh
set -e
export REPLAY_DRIVER=0 LIVE_REPLAY=0 ZERO_POST_MOTION=0
b=temporal_bench
for probe in probe angle; do
    src="$work/$probe-src"
    python3 "$b/kestrel_$probe.py" stage "$src" --tools "$tools"
    sh "$src/temporal_bench/build_chain.sh" "$cpp" "$work/$probe"
done
python3 "$b/kestrel_probe.py" collect "$bank" "$work/probe" "$worker" "$work/base"
python3 "$b/kestrel_angle.py" collect "$bank" "$work/angle" "$worker" "$work/oblique"
python3 "$b/kestrel_angle.py" collect "$bank" "$work/angle" "$worker" "$work/wide" --wide
python3 "$b/kestrel_angle.py" collect "$bank" "$work/angle" "$worker" "$work/near" --near
python3 "$b/kestrel_fit.py" "$work/base" "$work/base.json" --device cuda --verify
python3 "$b/kestrel_angle_fit.py" "$work/oblique" "$work/angle.json" --device cuda --verify
python3 "$b/kestrel_scale_fit.py" "$work/wide" "$work/scale.json" --device cuda --verify
python3 "$b/kestrel_band_fit.py" "$work/near" "$work/wide" "$work/band.json" --device cuda --verify
```

Sintel © Blender Foundation, www.sintel.org, CC BY 3.0.
