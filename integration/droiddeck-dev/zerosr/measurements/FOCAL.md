# Focal · Contrast and recovery at 1.5× · 30 December 2026

**Focal fixes the measured vertical half-pixel regression and recovers
more quickly from rapid skips. Balanced still has more contrast on
sharp inputs.** Keep Focal opt-in for host replay. The nine-pan averages
improve on [Crest](CREST.md) across all five quality measures on both
routes and both footprints. On the original six sharp pans, four-frame
error rises slightly. One more stalled clip ends on the wrong phase.

[Lift](LIFT.md) follows up on sharp contrast, split bursts and stalls.
It includes a phase-only build with Focal reconstruction.

[Observations](evidence/temporal/recurrent-30/focal.json) and
[verification code](../temporal_bench/focal_results.py) pair each run
with the same input bytes, labels, worker replies and targets. These
are jittered replays with 20% sharpening in Mesa llvmpipe. GPU denotes
the continuous shader. Integer denotes the portable quantized worker
with on-time replies. A skip loses a game picture. Single-frame models,
the production shaders, the optional post filter and defaults are unchanged.
The tests give no device timing, power or actual NPU scheduling result.

## Does the detail track the scene?

Each 720p to 1080p pan follows 192 Sintel patches for 12 moving frames.
The first four numbers are RMS errors in 8-bit luma codes. Lower is
better. Adjacent aligns errors one frame apart with bilinear interpolation.
Cycle aligns them exactly four frames apart. Fine measures the error
after subtracting the four-neighbor mean. Contrast divides the dot product
of output and target detail by target detail energy. One reproduces the
target amplitude. Uncorrelated grain cannot improve this measure in
expectation. See [the scoring method](GLIDE.md) and [the sampler](../temporal_bench/recurrent_subpixel.py).
Sintel © Blender Foundation, www.sintel.org, CC BY 3.0.

### Nine sharp pans

| Replay | Image | Adjacent | Cycle | Fine | Contrast |
|---|---:|---:|---:|---:|---:|
| Lab 13 Full | 5.290 | 4.350 | 4.521 | 4.998 | .3925 |
| Balanced GPU | 5.179 | 4.451 | 5.135 | 4.800 | .4789 |
| Crest GPU | 5.014 | 3.941 | 4.079 | 4.818 | .4130 |
| Focal GPU | 4.993 | 3.880 | 4.022 | 4.811 | .4144 |
| Balanced integer | 5.142 | 4.414 | 5.080 | 4.777 | .4845 |
| Crest integer | 4.976 | 3.909 | 4.029 | 4.784 | .4183 |
| Focal integer | 4.957 | 3.848 | 3.968 | 4.779 | .4194 |

The original six and the three newer pans have different texture and
motion. This run adds both Balanced routes on the three later pans.
On the original six sharp pans, Focal closes about **6%** of the remaining
contrast gap from Crest to Balanced. GPU moves from .3276 to .3338
(Balanced .4289) and integer from .3448 to .3506 (Balanced .4460).
Adjacent error falls 0.09% and 0.08%, but cycle error increases 0.76%
and 0.71%. Both cycle errors remain below [Glide](GLIDE.md) and Full.
The nine sheets have informed model choice. Treat these as development
comparisons, especially the single vertical example.

### Half a pixel down per frame

| Sharp input, sheet 8 | Image | Adjacent | Cycle | Fine | Contrast |
|---|---:|---:|---:|---:|---:|
| Lab 13 Full | 6.950 | 6.627 | 4.481 | 7.121 | .3975 |
| Glide GPU | 7.029 | 6.395 | 4.113 | 7.182 | .3662 |
| Crest GPU | 6.832 | 6.406 | 4.330 | 6.986 | .4092 |
| Focal GPU | 6.734 | 6.091 | 4.006 | 6.958 | .4065 |
| Glide integer | 7.015 | 6.362 | 4.069 | 7.165 | .3662 |
| Crest integer | 6.795 | 6.360 | 4.273 | 6.948 | .4106 |
| Focal integer | 6.712 | 6.048 | 3.951 | 6.927 | .4073 |

Vertical cycle error falls about 7.5% on both routes while aligned
contrast slips .003. With an averaged footprint the same pan improves
in both respects. Cycle falls from 1.832 to 1.693 on GPU and 1.847 to
1.701 on integer. Across all nine averaged pans, Focal reaches .3332
and .3479 contrast against Balanced's .3351 and .3470. Cycle errors
are 1.723 and 1.728 against Crest's 1.748 and 1.755.

### Other scale factors

In the separate 384 × 288 test, each fixed size has 12 clips on each
route. All 216 stored histories match Crest byte for byte. At 1.2×,
1⅓×, 2× and 3× all 96 displayed sequences also match. At the other
five widths, image, adjacent and cycle error all stay below Glide.
The table shows changes from **Crest** in percent. Positive is worse.

| Input width | Scale | GPU image / adjacent / cycle | Integer image / adjacent / cycle |
|---:|---:|---:|---:|
| 272 | 1.412× | +0.99 / +0.32 / +0.20 | +0.98 / +0.29 / +0.12 |
| 260 | 1.477× | +0.77 / +0.20 / +1.49 | +0.84 / +0.22 / +1.38 |
| 256 | 1.500× | −0.18 / −0.14 / +0.59 | −0.08 / −0.10 / +0.60 |
| 252 | 1.524× | −0.19 / −0.20 / +1.35 | −0.06 / −0.21 / +1.37 |
| 240 | 1.600× | −0.60 / −0.36 / +1.83 | −0.41 / −0.27 / +1.82 |

## When pictures are missing

Each clip presents 32 pictures under consecutive labels. The content
and projection advance together. Count each wrong phase at or after
the first disruption, even if it persists. Final counts clips ending
wrong. RMS gives each clip equal weight over surviving frames after
the disruption. The two new schedules used separate patch IDs after
the candidate was frozen. Subsets overlap their respective totals.

| Integer test | Clips | Wrong, Crest → Focal | Final | RMS |
|---|---:|---:|---:|---:|
| Existing bursts | 96 | 168 → 132 | 9 → 10 | 3.182 → 2.999 |
| Rapid | 16 | 44 → 17 | 1 → 1 | 3.433 → 2.746 |
| Spaced pairs | 16 | 35 → 22 | 0 → 0 | 3.571 → 3.123 |
| Stalled | 16 | 6 → 10 | 2 → 3 | 2.533 → 2.614 |
| New schedules | 32 | 82 → 75 | 2 → 2 | 3.437 → 3.293 |
| Three consecutive single skips | 16 | 45 → 35 | 2 → 2 | 3.275 → 2.916 |
| Double then single, another pair later | 16 | 37 → 40 | 0 → 0 | 3.591 → 3.632 |

Full made 591 and 184 wrong decisions on the two totals. Focal kept 60
of 96 and 14 of 32 clips entirely correct from the disruption onward,
up from 56 and 13. Before disruption, mistakes changed from 25 to 26
on the existing clips and stayed at four on the new clips. Pilot clip
2 loses lock after a stall. New clip 27 accounts for the three additional
split errors on a diagonal pan. The next recovery test should distinguish
a multi-picture jump from a weak one-step vote following a release.
Across the 48 isolated skips mistakes fell from 22 to 19. All 16 stop
clips remain correct after the event. All 36 older cadence controls
retain Crest's mistake locations.

## Implementation

[Focal](../temporal_bench/recurrent_focal.py) keeps Crest's hidden
layer and signed detail features. Three low-rank updates change the
output gains for slow vertical, other slow, and fast or diagonal travel.
Smooth weights depend on measured displacement. No exact ratio switch,
new texture read, extra attachment or history feedback is needed for
the display update. Each active rank adds a 12-term dot product, a bias
and a 16-term detail projection. Ranks are 3, 3 and 2. The existing
three-code cutoff, ramp to 15 and eleven-code cap still apply.

The fit used quadratic error statistics from 118 prior training replays
and ten extra high-texture motions, including both signs of the half-step.
The last layer was refit with temporal penalties. The vertical update
compresses a mixture of two refits. The other two optimize the factored
weights directly with L-BFGS. A stronger uniform correction increased
shimmer on diagonal pans. The [record](../temporal_bench/recurrent_focal.json)
contains the final factors, source and compiled shader hashes. The tables
use compiled output with rounding active.

A separate phase rule addresses the first missed picture when jitter
cancels much of the expected movement. It compares observed motion with
the one-extra-step prediction only on coherent, continuous input from
normal phase, with weak evidence for the incumbent and no active follow-up.
It seeds Crest's bounded velocity tracking so the next jump can be tested
immediately. This can change history on disrupted sequences.

## Replay

From the ZeroSR integration directory, use Python 3.11 or newer with
NumPy. The first command recomputes the tables from the stored results
without renders or captures. For a fresh draw, use NDK 28.2.13676358,
a patched DroidDeck C++ tree and new output paths. Select the Mesa
llvmpipe ICD using both `VK_DRIVER_FILES` and `VK_ICD_FILENAMES`.
Use the [integer worker](../temporal_bench/README.md#qualifying-spatial-defaults)
and the [Full split control](#building-the-full-control).
Stage [Crest](CREST.md#recheck) in a separate directory.

```sh
python3 temporal_bench/focal_results.py
python3 temporal_bench/recurrent_focal.py "$out" --tools "$ndk/shader-tools/linux-x86_64"
LIVE_REPLAY=0 ZERO_POST_MOTION=0 ZERO_REPLAY_CACHED=0 sh "$out/temporal_bench/build_chain.sh" "$cpp" "$exe"
python3 temporal_bench/recurrent_subpixel.py "$bank" "$worker" "$exe" "$row" --route worker --sheet 8
python3 temporal_bench/recurrent_rapid.py "$bank" "$worker" "$full" "$crest" "$exe" "$clip" --index 3
```

Use sheets 0–8 with and without `--covered` on `gpu` and `worker`.
Use rapid indices 0–31. The verified Sintel bank supplies validation
patches for the pans and training-split patches for the skip trials.
Keep the host compiler, driver and CPU fixed for byte comparisons.
The Focal executable reproduced byte for byte. Rebuilding the integer
worker and Full control changed their executable digests but reproduced
the tested frame hashes, phase streams and errors on rapid clip 3.
The rebuilt worker also reproduced the sharp vertical sheet on Focal.

### Building the Full control

Use an adjacent [ZeroSR checkout](https://github.com/daniel-h-0/ZeroSR)
or set `ZEROSR_ROOT` to its absolute path. Supply its
[verified Sintel patches](https://github.com/daniel-h-0/ZeroSR/blob/main/networks/SINTEL.md)
under `$bank`. For the original specialist, use the Lab 13 C++ tree
(`$lab_cpp`) and the release's compositor and NPU sources with this
version of the replay harness. The split dispatch avoids an intermittent
host rendering issue in the nine-phase dispatch. It keeps the same weights.
Run from `integration/droiddeck-dev/zerosr` with the release tag fetched.

```sh
lab=$(mktemp -d)
git archive dd-zero-13:integration/droiddeck-dev/zerosr compositor npu_sr | tar -x -C "$lab"
cp -r temporal_bench "$lab/"
LIVE_REPLAY=0 ZERO_POST_MOTION=0 ZERO_REPLAY_CACHED=0 python3 tests/resolve/network_control.py \
    "$lab_cpp" "$lab/compositor" "$ndk/shader-tools/linux-x86_64" "$full" \
    --grid15 split --full-tree "$lab"
python3 -m unittest discover -s temporal_bench -p 'test_focal*.py'
```

The integration pins the source hash of its own host header. Its optional
build switches differ from the experimental workspace. Both compiled
the same Focal shaders and host executable with the settings above.
