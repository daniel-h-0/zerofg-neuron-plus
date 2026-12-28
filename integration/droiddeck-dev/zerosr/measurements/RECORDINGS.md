# What survives on resampled game footage · 26 December 2026

The new profiles beat [Zero Lab 13 Grid Full](ZERO13.md) on image error
in **96 of 96** four-phase comparisons. Turning on jitter for the same
profile helped in **42 of 96**. Those are different decisions. At 2× and
above, consider jitter for scenes with aliasing. Closer to native, start
with the single-frame profile, especially for prefiltered content.

These tests use recorded imagery as a reference. They cannot tell us
how the game would render at a lower resolution, whether a hook would
jitter its projection correctly, or how often a live NPU could respond.
The [1080p render tests](CONTINUOUS.md) have independent, supersampled
truth and known motion. Keep the two sets of results separate.

## Comparing each route with its predecessor

Six Skyrim and six Ace Combat 7 clips each contribute eight source sizes.
The output is 1280 × 720. The GPU runs the 44-channel shader on the
laptop. Both NPU models use integer inference and the corresponding
Vulkan reconstruction. Each buffered source gets the right reply.
The jittered sweep gives every model the correct phase. Lab 13's
single-frame profile requests 20% sharpening, the new ones 0%. The old
spatial draw ignores that slider. Four phases use 20% on display.

**Which Lab 13 model?** The GPU used Full, with specialist weights
at exactly 2× and 1.5×. The NPU used Grid Lite features at every
size in this test. The release worker reserved its two special paths
for 960 × 540 or 1280 × 720 inputs going to **1920 × 1080**.
The [specialist comparison](PANEL.md) uses the same recordings
inside a 1080p output to exercise those two graphs. It also runs
the old networks through the current reconstruction filter.

| Current vs corresponding Lab 13 route | Image | Estimated motion | Detail | VMAF | NEG | Lower image / motion error |
|---|---:|---:|---:|---:|---:|---:|
| GPU single | −1.39% | +0.86% | +4.34 | +2.37 | +1.29 | 71 / 39 |
| NPU single | −3.44% | −1.22% | +5.01 | +2.45 | +1.45 | 87 / 58 |
| GPU four phases | −6.89% | −3.27% | +0.94 | +0.22 | +0.93 | 96 / 53 |
| NPU four phases | −7.15% | −3.67% | +1.29 | +0.21 | +0.95 | 96 / 60 |

Both single-frame routes beat their predecessor on VMAF in all 96
tests. With jitter the counts were 53 and 54. NEG limits the reward
for sharpening. Both video scores use an assumed 30 fps. A gain in
image fidelity does not guarantee steadier edges.

Against the first continuous GPU model **C9** at 20%, single-frame
GPU reduced image and motion error by 6.00% and 10.23% but lost
9.32 points of aligned contrast and 3.39 VMAF. With both jittered,
GPU cut errors by 7.49% and 4.56%, lost 0.92 VMAF and gained 0.56 NEG.
The comparison with **FSR 1** at 20% uses unshifted inputs. GPU and
NPU cut both errors in 96 and 95 cases respectively, with mean VMAF
differences of −0.64 and −0.46. See [the matched contrast tests](PERCEPTION.md)
on renders for a way to control this variable.

## Using Full as a common GPU reference

| Relative to Lab 13 Full | Image | Change at a fixed pixel | Change along estimated motion | Chroma | SSIM | Detail | Lower image / motion error |
|---|---:|---:|---:|---:|---:|---:|---:|
| Single frame, GPU | −1.39% | +0.91% | +0.86% | −1.83% | −0.00065 | +4.34 | 71 / 39 |
| Single frame, NPU estimate | −1.31% | +1.47% | +1.17% | −1.98% | −0.00029 | +4.92 | 72 / 32 |
| Four phases, GPU | −6.89% | −1.80% | −3.27% | −10.25% | +0.00904 | +0.94 | 96 / 53 |
| Four phases, NPU estimate | −6.74% | −1.78% | −3.32% | −10.30% | +0.00903 | +1.29 | 96 / 57 |

Each percentage is the mean paired change in RMS error across clips
and sizes. Lower is better. SSIM is the absolute difference. Detail is
the change in contrast aligned with the reference, in percentage points.
Each row counts the same clips multiple times at different scales.
There are twelve distinct clip identities, including three tests
of nearly the same ratio per clip. Use the size breakdown too.

**Exactly 2× favors Full on single-frame image error.** At 640 × 360,
Lab 13 Full switched to its specialist. GPU image error rose 1.14% and NPU
image error rose 1.45% against that model. Motion error fell 1.84% and
2.95%. The old specialist also cut image error by 2.17% compared with
forcing Lab 13's general model on the identical inputs. The new filters
beat the general model by 1.05% and 0.76%. A control away from both
special sizes reproduced the Lab 13 result.

At 639 × 360, 641 × 360, 640 × 359 and 640 × 361, GPU image / motion
errors averaged −1.12% / −0.32% against Lab 13, NPU −0.93% / −1.47%.
Jittered image error fell on all 48 comparisons on both routes, while
motion error increased 0.62% and 0.09% on average. These neighbors are
separate from the 96 comparisons above.

## Exact ratios on the same recordings

For exactly 1.5×, trim one column from each side of the 1280 × 720
reference. Sampling 852 × 480 from the original exposure at that
position gives the correct ratio to 1278 × 720 on both axes. The new
reference is a byte-for-byte crop. Every row below uses the matching
release route and 12 clips. The 2× rows use the full 1280 × 720 reference.

| Input | GPU image / motion | NPU image / motion | Lower motion, GPU / NPU |
|---|---:|---:|---:|
| 1.5× single | −2.71% / +0.33% | −2.99% / −0.76% | 5 / 6 |
| 1.5× four phases | −5.51% / −0.50% | −5.97% / −0.78% | 3 / 3 |
| 2× single | +1.14% / −1.84% | −1.37% / −3.78% | 10 / 12 |
| 2× four phases | −5.64% / +0.80% | −6.88% / −0.38% | 3 / 6 |

At 1.5×, Full's specialist raised single-frame error 0.90% against
its own general weights. It cut jittered error 0.29%. At the four
surrounding sizes (one pixel either way on each axis), single-frame GPU
and NPU beat the release on 44 and 48 of 48 image tests. With jitter,
both won all 48. On the exact crop, enabling jitter on the new GPU
increased image and motion error by 6.74% and 15.18%. NPU saw increases
of 6.37% and 14.14%. At 2× the direction changes, as shown below.

## Same model with jitter on and off

Each cell shows the change in image / motion error in percent over
twelve clips. The first two columns compare to the ordinary unshifted
single frame. The last two compare to the **same shifted input**
reconstructed by the spatial filter alone, offset by the known phase.
This second control removes the difference in sampling. It still changes
the reconstruction filter, including the display sharpening and HUD
handling, as well as removing history.

| Render size | GPU vs single | NPU vs single | GPU vs shifted spatial | NPU vs shifted spatial |
|---|---:|---:|---:|---:|
| 511 × 287 | −12.79 / −14.15 | −12.82 / −13.04 | −14.14 / −29.27 | −13.88 / −28.15 |
| 640 × 360 | −9.67 / −2.79 | −9.90 / −2.18 | −10.15 / −19.66 | −10.08 / −18.88 |
| 852 × 480 | +6.54 / +15.08 | +6.24 / +14.34 | +7.32 / +12.29 | +7.06 / +12.08 |
| 853 × 480 | +6.50 / +14.86 | +6.33 / +13.94 | +6.92 / +10.93 | +6.67 / +10.70 |
| 854 × 480 | +5.45 / +12.10 | +5.31 / +11.27 | +6.70 / +9.56 | +6.46 / +9.29 |
| 961 × 541 | +26.08 / +36.04 | +25.99 / +35.83 | +24.10 / +33.17 | +24.25 / +33.53 |
| 1280 × 547 | +57.20 / +81.36 | +58.72 / +80.79 | +41.77 / +61.06 | +42.59 / +61.66 |
| 1278 × 718 | +86.24 / +116.42 | +87.11 / +111.70 | +78.24 / +98.63 | +80.66 / +100.49 |

The single-frame errors are small close to native, so a small absolute
change can look large here. The image already contains the recorded
texture, edges and any aliasing. A real change of projection can expose
different detail. In this test a fresh shift affects the whole picture,
including any screen-fixed elements. The shader still has to protect
unshifted overlays in a game.

## When the detector has to find the phase

The replay also ran without telling the detector the phase. The original
Full detector lost ten scored sequences. Four more had an earlier error,
so the comparison includes their actual histories. Across the 86 accepted
comparisons the new GPU reduced image / motion error by 6.59% / 3.32%
and the NPU estimate by 6.50% / 3.39%. The previous continuous detector
lost eight scored sequences per route. The revised detector reproduced
all 96 known-phase output tails on each route, including the preceding
frame. A wrong phase from frame 13 onward excludes a detected result.

## Separate check against the released hardware

On eight additional 852 × 480 replays, the Lab 13 baselines are archived
Adreno Full and Hexagon worker readbacks. The new results are still
laptop results. Comparing like routes, single-frame image / motion errors
changed by −1.41% / +1.11% for GPU and −2.49% / −0.17% for NPU. In
four-phase mode they changed by −7.28% / −2.17% and −7.50% / −2.07%
over seven accepted clips. Both release routes lost frames 33–35 in
`c_walk_r1`. The [record](evidence/temporal/recordings-26.json) keeps
both rejection records. The release worker buffer is aligned by source
identity and drained for the final picture.

The [Grid Lite reference](../spatial/grid_features.cpp) also replayed
these clips with the release compositor. Against the accepted HTP
readbacks the largest per-clip relative differences were 0.251% for
image error, 0.396% for screen-space change and 0.348% for estimated
motion. On each clip 99.9% of RGB values were within six code values,
but the largest single difference was 117. The host missed none of the
three labels that failed on the handheld. Keep that clip excluded from
the jittered hardware comparison.

## Reproduction

From the ZeroSR directory, the following commands use the stored
per-clip scores. Add `--each` for individual deltas or `--size 961x541`
to select a row in the sweep.

```sh
file=measurements/evidence/temporal/recordings-26.json
for ref in lab general detected single placed
do
    python3 temporal_bench/recording_pairs.py "$file" --against "$ref"
done
python3 temporal_bench/recording_pairs.py "$file" --group neighbors
python3 temporal_bench/recording_pairs.py "$file" --group device
video=measurements/evidence/temporal/game-video-26.json
crop=measurements/evidence/temporal/specialist-26.json
for ref in lab full single c9 fsr
do
    python3 temporal_bench/recording_video.py "$file" "$video" --against "$ref"
done
python3 temporal_bench/recording_video.py "$file" "$video" --agreement
python3 temporal_bench/recording_video.py "$file" "$video" --size 640x360
python3 temporal_bench/recording_video.py "$file" "$video" --crop "$crop"
python3 temporal_bench/recording_video.py "$file" "$video" --crop "$crop" --against general
python3 temporal_bench/recording_video.py "$file" "$video" --crop "$crop" --size neighbors
```

The original recordings stay private. [real.py](../temporal_bench/real.py)
removes the recorded jitter for the reference and uses the same Lanczos
sampler for both source grids. The two references must match byte for
byte. For the shifted spatial control, add the source frame's jitter
offset in input pixels to the spatial sample position. The buffered
path uses the offset belonging to the reply. Zero shifts reproduced
the ordinary spatial output on both routes at all eight sizes in the
control clip.

[recorded.py](../temporal_bench/recorded.py) starts at frame 14 and
uses frame 13 for the first change. The `--estimate-motion` option
uses OpenCV DIS on the reference in both directions. The mask rejects
mismatched positions and brightness changes. It retained 143,668,497
of 162,201,600 tested positions over the 20 references. The saved
correspondence digest covers the coordinates and mask. [structure.py](../temporal_bench/structure.py)
checks chroma and SSIM. Output hashes cover the aligned tail including
the predecessor. Phase traces and the alternate replay binaries are
identified by their digests. The saved tables can be checked without
an Android device, game recordings, model weights or OpenCV.
