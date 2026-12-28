# A pan with a known answer · 27 December 2026

**Full holds up better during a sharp 1.5× pan.** With four phases,
R7 GPU leads Full by 1.624 dB at rest but falls 0.496 dB behind over
the pan. In the last eight pictures R7 tracks every phase correctly.
Full misses one. R7 still trails by 0.433 dB and its motion error
is 4.648 versus 3.272. Correct camera labels alone cannot fix this.

At 2× with sharp input, R7 wins on both image and motion during the
pan. With area-filtered input, R7 jitter has higher image PSNR and
higher motion error than Full jitter at both sizes. The
[single-frame test](LUMA.md) and the [game comparisons](TRACKING.md)
serve different purposes. This experiment gives every method the
same known translation, reference and visibility.

## Image quality and movement

Read each triplet as **Lab 13 Full / R7 GPU / R7 NPU reference**.
Rest and Pan are luma PSNR in dB, higher is better. Change is RMS
change in the error on the moving surface, in levels out of 255.
Lower is steadier. Each change score includes the transition from
rest. Both models receive centered samples for single and four
shifted projections for jitter. The prescribed offsets are the same
on all three routes. Each tracker makes its own decisions.

| Scale | Sampling | Mode | Rest | Pan | Change during pan |
|---|---|---|---:|---:|---:|
| 2× | Center | Single | 30.430 / 30.336 / 30.436 | 30.429 / 30.335 / 30.434 | 6.495 / 6.343 / 6.090 |
| 2× | Center | Jitter | 33.080 / 34.431 / 34.432 | 31.254 / 32.355 / 32.416 | 4.222 / 3.389 / 3.328 |
| 2× | Area | Single | 31.657 / 31.648 / 31.762 | 31.658 / 31.647 / 31.762 | 2.671 / 2.784 / 2.652 |
| 2× | Area | Jitter | 32.136 / 32.757 / 32.779 | 31.971 / 32.313 / 32.395 | 1.272 / 1.557 / 1.543 |
| 1.5× | Center | Single | 30.866 / 30.573 / 30.699 | 30.863 / 30.565 / 30.691 | 7.025 / 7.321 / 7.115 |
| 1.5× | Center | Jitter | 36.128 / 37.752 / 37.763 | 33.561 / 33.065 / 33.124 | 4.010 / 5.273 / 5.223 |
| 1.5× | Area | Single | 33.512 / 33.590 / 33.721 | 33.506 / 33.584 / 33.714 | 2.342 / 2.478 / 2.431 |
| 1.5× | Area | Jitter | 34.478 / 35.094 / 35.124 | 34.309 / 34.719 / 34.848 | 1.444 / 1.869 / 1.882 |

During the sharp 1.5× jittered pan, [one-pixel contrast](TRACKING.md#detail-grain-and-the-grid)
aligned with the reference is 41.0 / 47.7 / 48.5%. The unaligned
component rises from 3.216 for Full to 3.731 and 3.743. The additional
detail includes extra texture. On this test it is possible to increase
contrast and add distracting noise at the same time.

In 36 jittered trials, Full made 33 wrong decisions out of 900 and
each R7 route made 13. At 2× on center samples that count was 23 / 6 / 6.
All three missed seven on 1.5× center samples. Only Full missed any
on filtered input, three at 2×.

## Isolating the spatial network

**In the sharp 1.5× pan, removing the continuous GPU correction
improves both image and motion on all nine sheets, even in single
mode.** The same holds for continuous NPU jitter. Lab 13 Full’s
corrections improve both scores on all nine sheets in both modes.
The choice of spatial network matters independently of phase recovery.

Here every column uses R7’s display filter. Zero fills all four knots
at every input pixel with byte 128. R7 still computes the cubic base,
contrast limits and, in jitter mode, the learned history filter. Full
supplies the old GPU correction. Lab NPU uses the release integer plans
and residuals. GPU and NPU are the continuous networks. At a given
setting the inputs, targets, scoring sites, sharpening and phase
decisions agree across all five columns. Correction-dependent gains and
history can still respond differently. The original Full path in the
table above has its own display and tracker.

Each entry is **pan PSNR / change error**. Higher PSNR and lower
change are better. The first table’s two R7 paths are repeated here.

| Scale | Input | Mode | Zero | Full | Lab NPU | GPU | NPU |
|---|---|---|---:|---:|---:|---:|---:|
| 2× | Center | Single | 30.230 / 6.120 | 30.547 / 6.157 | 30.008 / 7.523 | 30.335 / 6.343 | 30.434 / 6.090 |
| 2× | Center | Jitter | 32.163 / 3.007 | 32.504 / 3.106 | 32.183 / 3.672 | 32.355 / 3.389 | 32.416 / 3.328 |
| 2× | Area | Single | 31.155 / 2.501 | 31.715 / 2.511 | 31.768 / 3.174 | 31.647 / 2.784 | 31.762 / 2.652 |
| 2× | Area | Jitter | 31.740 / 1.302 | 32.184 / 1.337 | 32.348 / 1.561 | 32.313 / 1.557 | 32.395 / 1.543 |
| 1.5× | Center | Single | 30.708 / 6.893 | 31.083 / 6.514 | 30.468 / 7.301 | 30.565 / 7.321 | 30.691 / 7.115 |
| 1.5× | Center | Jitter | 33.263 / 4.668 | 33.528 / 4.579 | 33.148 / 4.961 | 33.065 / 5.273 | 33.124 / 5.223 |
| 1.5× | Area | Single | 32.938 / 2.307 | 33.554 / 2.170 | 33.433 / 2.277 | 33.584 / 2.478 | 33.714 / 2.431 |
| 1.5× | Area | Jitter | 33.814 / 1.641 | 34.347 / 1.608 | 34.343 / 1.647 | 34.719 / 1.869 | 34.848 / 1.882 |

On sharp 1.5× jitter, GPU goes from 37.752 dB at rest to 33.065 in
motion. Zero goes from 37.594 to 33.263. Full in R7 goes from 37.664
to 33.528. During that pan the continuous GPU recovers 47.7% of the
true one-pixel contrast compared with Full’s 43.1%, but has 3.731
levels of unaligned detail compared with 3.209. Their motion errors
are 5.273 and 4.579. A sharper image can have less accurate texture.

With area input, both continuous networks lower image error and
increase change error relative to Zero in **all 36** comparisons
per network. The zero control keeps less real contrast in every row.
Use it to tell where detail and noise enter the picture. Disabling
all spatial correction would also discard the large filtered gains,
especially at 1.5×.

## What moved

Nine sheets each contain 192 crops from the same verified 1,728-patch
validation split. Crop each piece to 192 × 168, arrange 16 across and
12 down, and reflect the outer margins to form 3840 × 2160. The 1080p
reference averages blocks of 2 × 2. Integrate each input footprint
against that original high-resolution image before rounding. Area uses
the full 3 × 3 or 4 × 4 block and Center uses its central 1 × 1 or 2 × 2.

Each 32-frame sequence stands still for twenty draws and pans by
one **output** pixel per draw for twelve. Alternate direction by
sheet. Score every crop's central 72 × 60 pixels from draws 13–20
at rest and 21–32 in motion. Follow the known translation exactly.
The first motion score compares draw 21 with draw 20. Pool squared
errors in these identical interiors before taking logarithms or
square roots. These are grayscale laptop Vulkan runs at normal
display settings with every integer reply available. They measure
translation of still images. They exclude game motion, changes in
visibility and handheld cost.

Repeat the entire Full 1.5× series. Thirty of 36 picture hashes differ
between runs. All phase decisions match. Each full-pan score shifts
by less than 0.00004 dB and 0.00015 levels of motion error. At rest
even Full single can vary slightly, up to 0.015 levels of change on
this repeat. Use the first run throughout and retain both in the
[ledger](evidence/temporal/natural-motion-27.json).

The [host dispatch check](../tests/resolve/README.md#repeating-the-15-full-comparison)
subsequently reproduced this with the old nine-phase GPU head.
On the same 36 settings the two split implementations agreed on
two passes each, including warmup. Lab 13 Full matched the first
archived output on 16 of 36 streams. It matched at least one of
the two archived outputs on 26. Full single at rest now has zero
change. Compared with the first run in the table, pooled pan PSNR
changed by less than 0.000002 dB and change by less than 0.000003
levels. The small aggregate difference can hide conspicuous isolated
pixels. At 2×, all 36 Full streams matched the archive exactly.

A subsequent viewer export rejected a disagreement on the Timber
sheet. Of 14 further sharp single-frame runs with Full through R8,
the split head using the shared tile gave 14 identical outputs.
With direct reads, one of the 14 runs differed at four pixels, by
up to six levels. All four were outside the displayed crops.
Keep checking the complete frames even when the crops look identical.
The viewer uses the split head with the shared tile on both Full
paths and requires agreement with the second build on each stream.

## Inspect the pixels

The [motion viewer](../temporal_bench/pan_view.py) compares the original
Full display to five paths through [R8](RAMPS.md). Use **Same filter**
to hold the tracker, sharpening and reconstruction constant. The two
NPU models use aligned integer replies on the laptop.

These two examples illustrate why the type of input and phase counts
matter. The crops use sharp sampling with four projections. Each entry
shows RMS image error at rest, RMS image error in motion and RMS change
in the moving error, all in levels out of 255. Lower is better.
Sheet and crop numbers in the viewer start at one.

| Route | Weave at 1.5× · sheet 2 crop 38 | Hair at 2× · sheet 2 crop 85 |
|---|---:|---:|
| Lab 13 Full | 9.09 / 9.41 / 4.37 | 7.51 / 9.75 / 5.95 |
| Full in R8 | 7.99 / 9.93 / 6.66 | 6.82 / 8.20 / 2.76 |
| Lab NPU in R8 | 7.99 / 10.36 / 7.73 | 6.91 / 8.96 / 3.55 |
| No spatial correction | 8.02 / 10.25 / 7.09 | 6.95 / 8.82 / 2.87 |
| R8 GPU | 7.90 / 10.48 / 8.43 | 6.86 / 8.43 / 3.04 |
| R8 NPU | 7.90 / 10.45 / 8.35 | 6.82 / 8.23 / 2.96 |

On the weave, all trackers agree. Full's own filter is steadier than
the same correction in R8. On hair, Full has six wrong projection
labels during the scored interval. The other five routes have none.
These are individual patches. Use the nine sheets above for pooled
results. The viewer keeps a one-pixel border for the fine error and
the last warm-up picture for the first change. Playback never scores
the loop back to the start.

## Reproduce

From the ZeroSR directory, verify the retained ledger with NumPy.
The [audit](../temporal_bench/natural_scores.py) checks the projection
schedule, reference identity, repeat, temporal bounds and decomposition
of the high-frequency error.

~~~sh
e=measurements/evidence/temporal
python3 temporal_bench/natural_scores.py "$e/natural-motion-27.json"
~~~

For new runs prepare the bank as in [the luma comparison](LUMA.md).
Supply the Full and R7 host chains and the matching integer worker.
The [renderer](../temporal_bench/natural_motion.py) produces one
record per trial and removes the temporary pictures. Use a fresh
output root for each build. For a matching set of binaries the scorer
can rebuild a ledger beside the same `tracking-27.json` and its
referenced evidence.

~~~sh
python3 temporal_bench/natural_motion.py "$bank" "$work/first" "$full" "$r7" "$worker"
python3 temporal_bench/natural_motion.py "$bank" "$work/again" "$full" "$r7" "$worker" --repeat
python3 temporal_bench/natural_scores.py "$e/another.json" --collect "$work/first" "$work/again"
~~~

To repeat the [matched controls](../temporal_bench/natural_controls.py),
build the [control executable](../tests/resolve/network_control.py) with
the same patched source tree and Lab 13 compositor as in the
[network comparison](TRACKING.md#comparing-networks-within-r7).
Use the release `htp_models/zerosr20` and `htp_models/zerosr15` plan
directories. The [integer replay](../spatial/specialist_ref.py) verifies
the two hashes in each directory. Render the 72 settings in a fresh
folder or use `--sheet` with indices 0 through 8 separately.

~~~sh
python3 tests/resolve/network_control.py "$cpp" "$legacy" "$shader_tools" "$control"
python3 temporal_bench/natural_controls.py "$work/matched" --render \
    "$bank" "$r7" "$control" "$grid20" "$grid15"
python3 temporal_bench/natural_controls.py "$e/controls.json" --collect "$work/matched"
~~~

To verify the [retained comparison](evidence/temporal/natural-controls-27.json)
without binaries, read it directly. The audit checks the parent runs
and both build identities. The last two columns count how many of
the nine sheets beat Zero separately on image and change. The
additional `full` line shows the original automatic release.

~~~sh
python3 temporal_bench/natural_controls.py "$e/natural-controls-27.json"
~~~

To make a local HTML viewer, use the R8 executables from the
[gradient check](RAMPS.md), both pairs of split builds from the
[host dispatch check](../tests/resolve/README.md#repeating-the-15-full-comparison)
and the two release directories under one plans directory.
The data come from the same validation split. Camera and phase decisions
must match the motion ledger. A wrong control build can silently send
the old corrections through the old tracker, so verify both before
interpreting a comparison. The exporter rejects a mismatched full-frame
hash or phase trace on either Full path. The encoder checks every
decoded strip.
The generated HTML contains no model files, absolute paths or remote
image dependencies. Keep all resulting files outside the checkout.

~~~sh
python3 temporal_bench/pan_view.py "$work/strips" --compact render \
    "$bank" "$work/full-split" "$r8" "$worker" "$work/control-split" "$plans" \
    --check-full "$work/full-split-direct" --check-control "$work/control-split-direct"
python3 temporal_bench/pan_view.py "$work/strips" --compact pack "$work/motion.html"
~~~

Omit `--compact` from both commands for fifteen textures instead of
five. Pass `--gallery` after the page name to include navigation to
the sibling private pages. For both versions the decoder uses the
browser's built-in Deflate stream.

## Add a pair of trial networks

Use the same binaries and headers as in the [render size comparison](RATIOS.md#repeating-the-test).
Keep the six original controls in `$work/strips`. The trial render runs all
nine sheets, even for a small preview. It repeats both trials and runs both
Full checks. A different phase trace, exposure, worker reply for the original
network or full-frame digest for the displayed controls invalidates the pair.

~~~sh
python3 temporal_bench/pan_fit.py render "$work/changes" "$bank" \
    --full "$work/full-split" --check-full "$work/full-split-direct" \
    --control "$work/control-split" --check-control "$work/control-split-direct" \
    --current "$work/chain" --worker "$work/ref" \
    --trial "$work/trial" --trial-worker "$work/trial-ref" \
    --weights compositor/zsr_weights.h npu_sr/knot_weights.h \
        "$trial/compositor/zsr_weights.h" "$trial/npu_sr/knot_weights.h"
python3 temporal_bench/pan_fit.py score "$work/pan.json" \
    --collect "$work/changes" --reference "$work/scores.json"
python3 temporal_bench/pan_fit.py pack "$work/pan.json" "$work/strips" \
    "$work/changes" "$work/compared.html" --compact --reference "$work/scores.json"
~~~

Use `--sheets` to split the render. Collection checks all 72 exposures and
the selected strips. Use `--gallery` in place of `--compact` for the full
private page after rendering all the original strips. A copied link retains
the two models, sample placement, frame and diagnostic view.

Sintel © copyright Blender Foundation | www.sintel.org |
[CC BY 3.0](https://creativecommons.org/licenses/by/3.0/) ·
[sharing terms](https://durian.blender.org/sharing/) ·
[Xiph images](https://media.xiph.org/sintel/). Grayscale patches were
cropped, translated and resampled. Only measurements are included.
