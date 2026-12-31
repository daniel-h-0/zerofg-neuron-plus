# Wren · diagonal detail and phase recovery · 31 December 2026 UTC

**Follow-up.** [Lark](LARK.md) completes the Smooth controls, measures
periodic error and revisits Two 42, Three 42 and phase cost. The
measurements below describe the original Wren experiment.

**Keep the shipping defaults.** Wren closes another 15–18% of the gap from
[Finch](FINCH.md) to Balanced in forward sharp contrast at 1.5×, and 29–34%
in reverse. It reduces all four errors for both directions, input filters
and routes. It also recovers more genuine triple skips. Test the separate
Smooth option for grain. The largest open issues are false triple decisions,
the cost of the phase shader and on-device validation.

These are software Vulkan replays at 1080p with four-phase jitter and
20% sharpening. GPU denotes the shader path. Integer uses the reference
worker with on-time replies. Both run the same learned display correction.
The ordinary single-frame network, worker models and device settings stay
unchanged. No hardware timing or NPU quality claim follows from these numbers.

## What changed

1. **Direction** checks both components of the motion average before
   applying Finch’s detail gain. It changes only the quad vertex shader.
   The [28-pan comparison](FINCH.md#direction-check-on-the-host) includes
   both routes. The native builds now pass the matched comparison too.
2. **Wren** keeps that check. A new rank-two readout learns from the
   actual per-frame gate and RGB-derived luma with detail disabled.
   The 72 coefficients combine 24 local signals with 12 state values.
   The fit penalizes high-frequency error orthogonal to the target and
   constrains cycle error in both directions. A separate phase decision
   compares predictions for two skips, three skips and acceleration even
   when an earlier vote picked two. It checks transverse evidence on
   repeated short losses and allows a straight-line speed change on
   short histories. No case identifiers enter the shaders.
3. **Smooth** adds a display-only correction. It reuses four registered
   samples and attenuates outliers. Their contribution fades between
   three and ten luma codes of local range. The phase and quad stages
   match Wren. Smooth has 56 separate motion results. Only Wren ran
   the disruption and other-ratio suites.

## Sharp motion at 1.5×

The same 192 validation patches move by (+1.25, −0.5) output pixels or the
exact reverse. Contrast is the projection on target high-frequency detail.
Error changes below compare Wren with Finch. Negative error changes are better.

| Direction | Route | Finch contrast | Wren | Balanced | Image | Adjacent | Cycle | Fine | Residual |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Forward | GPU | .35733 | .36315 | .39026 | −0.18% | −1.26% | −1.55% | −0.98% | −1.18% |
| Forward | Integer | .36683 | .37204 | .40130 | −0.12% | −1.19% | −1.45% | −0.93% | −1.23% |
| Reverse | GPU | .38664 | .39084 | .39906 | −0.19% | −1.02% | −0.26% | −0.63% | −0.47% |
| Reverse | Integer | .39737 | .40110 | .41022 | −0.14% | −0.99% | −0.25% | −0.60% | −0.53% |

Wren and Smooth also beat Balanced and Lab 13 Full on all four errors
on these sharp pans. Wren’s contrast is still 6.9–7.3% below
Balanced going forward and 2.1–2.2% below it in reverse. The residual column measures
fine output orthogonal to the reference after fitting a single gain.

* The original six sharp pans gain 0.25–0.31% contrast and lower
  cycle error 0.78–0.83%. All nine gain 0.06–0.07% contrast and
  lower cycle error 0.10–0.11%. Both pools improve on all four errors.
* The +1.25 horizontal pan returns to Cove. That clears the cycle
  regression at a cost of 0.78–0.81% contrast and 0.10–0.12% more
  image error relative to Finch. Individual pans can move against the pool.
* At 1248 × 702, forward contrast falls up to 0.065%. At 1312 × 738,
  contrast improves but image error rises up to 0.074%. At both nearby
  sizes, cycle, adjacent and fine errors improve in both directions.
* All 216 ratio, 36 order, 48 reverse and 16 spacing results match
  Finch exactly. These short controls do not qualify dynamic resizing.

## Grain

Full-frame residual can hide grain in smooth patches. The independent
[grain check](../temporal_bench/wren_grain.py) selects a pixel when the
target center and four direct neighbors span at most three codes. It
measures the RMS of center error minus mean neighbor error on 6,086,355
samples per row and route, in 8-bit luma codes. Lower is better.

| Input | Direction | GPU Finch → Wren → Smooth | Integer Finch → Wren → Smooth |
| --- | --- | --- | --- |
| Sharp | Forward | .43903 → .43924 → .43677 | .43879 → .43883 → .43629 |
| Sharp | Reverse | .43038 → .43107 → .42950 | .43023 → .43084 → .42930 |
| Averaged | Forward | .44478 → .44517 → .44293 | .44439 → .44490 → .44264 |
| Averaged | Reverse | .44388 → .44444 → .44196 | .44338 → .44418 → .44164 |

Wren alone increases smooth-region error by 0.008–0.179%. Smooth reduces
it by 0.20–0.57% from Finch. All eight principal comparisons keep Wren’s
contrast gains over Finch. These small differences need visual confirmation
on real skies and gradients. The test cannot exclude a periodic grid.

## Recovery

Each pair shares a camera path. One clock loses pictures. Its partner
delivers every picture while accelerating. Wrong phases count from the
first affected arrival through frame 31. Clean means no wrong phase in
that window. Totals include difficult starts. All counts are Finch → Wren.

| Clips | Wrong phases | Clean clips | Wrong at last frame |
| --- | ---: | ---: | ---: |
| Previous 2,548 | 3,885 → 3,822 | 1,328 → 1,353 | 241 → 237 |
| New 128 | 116 → 107 | 82 → 87 | 1 → 1 |
| All 2,676 | 4,001 → 3,929 | 1,410 → 1,440 | 242 → 238 |
| All 242 genuine triples | 358 → 329 | 82 → 101 | 8 → 7 |
| Their acceleration controls | 277 → 242 | 158 → 167 | 3 → 3 |

The last two rows are subsets. On the 218 triple pairs where both clocks
started clean under both methods, the first decision is correct on both
clocks in 60 → 73 pairs. Across 1,795 arrivals with distinct expected
phases, joint successes rise from 1,355 to 1,396. A first-arrival miss
is still common. On all clips, pre-event errors remain at 804. Equal-clip
post-event image RMS falls from 3.1031 to 3.0939.

**New controls.** Both programs were frozen before testing 32 additional
[paths](../temporal_bench/wren_control.py) with each of two and three
missing pictures and their matched speed changes. These are remixed
training-bank mosaics with 384 tiles outside the detail fit. The artwork
can overlap earlier controls. Real triple misses fall 31 → 27 and
speed-control misses 42 → 36. Joint first successes rise 9 → 13 of
30 clean starts. Doubles go the other way, 18 → 19 misses and 20 → 19
joint first successes. Double-speed misses stay at 25.

**Inspect these clips** in the offline report. Indices are zero-based.

* Held 30 loses frame 23 under both methods. Wren recovers frame 27.
  Advance 59 clears frames 30 and 31, with misses at 20 and 21 before
  the event. Channel 55 stays clean. These cases informed tuning.
* Fresh 11 gains five wrong phases at 24–28, Fresh 23 adds 24,
  Drift 18 adds 22–24 and Rotate 11 trades 25 for 26–27.
* Three 42 clears frame 25 while Two 42 adds it on the same mosaic.
  Preserve that pair when refining the two-versus-three decision.

## Native readiness

The three native-only trials use DroidDeck `cc7a51d`, ZeroFG `1e4b887`
and NDK 28.2.13676358. Compared with the preceding build, Direction
changes the quad module, Wren changes phase and both arbitrary-ratio
fragments, and Smooth changes only those two display fragments. Each
passed 116 route tests. The matched pairs use the same reference
worker files. Independent compiler outputs need not be binary identical.

Offline Turnip fragment counts for Adreno 740 exclude vertex cost.
The measured programs report zero private loads and stores.

| Stage | Finch instructions | Wren | Smooth | Registers | Maximum waves |
| --- | ---: | ---: | ---: | ---: | ---: |
| Phase | 5,392 | 6,016 | 6,016 | 24 | 4 |
| Display | 4,671 | 4,665 | 4,658 | 24 | 4 |
| Debug display | 4,639 | 4,619 | 4,627 | 37 | 2 |

Before promotion, measure the extra phase work and diagnostic register
cost on device, including power, late worker replies, presentation and
dynamic resizing. Recheck the five regressions above, expand the grain
test to real captures and run Smooth on the full suite. No APK was
signed or installed. No default changed.

## Reproduce

From the ZeroSR integration directory, use the [Finch setup](FINCH.md#reproduce)
for the software Vulkan driver, dataset, tools, worker and Finch replay.
Use Python 3.11+ and NumPy. Choose new output paths. The
[evidence](evidence/temporal/recurrent-30/wren.json) includes hashes,
schedules and scores without image data.

```sh
export LIVE_REPLAY=0 ZERO_POST_MOTION=0 REPLAY_DRIVER=0
python3 temporal_bench/wren_results.py --check-training "$bank"
python3 temporal_bench/recurrent_wren.py "$wren_src" --tools "$tools"
sh "$wren_src/temporal_bench/build_chain.sh" "$cpp" "$wren"
python3 temporal_bench/wren_smooth.py "$smooth_src" --tools "$tools"
sh "$smooth_src/temporal_bench/build_chain.sh" "$cpp" "$smooth"
python3 temporal_bench/wren_results.py --replay "$bank" "$worker" "$finch" "$wren"
python3 temporal_bench/wren_results.py --smooth "$bank" "$worker" "$smooth"
python3 temporal_bench/wren_grain.py "$bank" "$worker" "$finch" "$wren" "$smooth"
```

The fit also needs SciPy. Use fresh paths for the probe and statistics.
The probe clears the readout after each frame. Its output is for training
only. Capture accepts selected indices 0–15 or all 16 by default.

```sh
export OPENBLAS_NUM_THREADS=1 OMP_NUM_THREADS=1
python3 temporal_bench/wren_fit.py stage "$probe_src" --tools "$tools"
sh "$probe_src/temporal_bench/build_chain.sh" "$cpp" "$probe"
python3 temporal_bench/wren_fit.py capture "$bank" "$worker" "$probe" "$moments"
python3 temporal_bench/wren_fit.py fit "$moments" "$weights"
```

The retained moments reproduced the pinned projection. A fresh capture
of the first batch matched byte for byte. The fit uses the same tile
selection as Finch. Sintel © Blender Foundation, www.sintel.org, CC BY 3.0.
