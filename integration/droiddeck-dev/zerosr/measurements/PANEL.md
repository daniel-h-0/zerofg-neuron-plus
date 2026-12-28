# Lab 13 specialists on game recordings · 26 December 2026

## R3 update after the grid and grain report

**Use single-frame by default for these filtered 1.5× sources.** At
2× the choice depends on the goal. Lab 13 Full wins on single-frame
image error. The new GPU and NPU paths reduce motion error. Given
four correctly labelled projections, both beat Full on image error
in all twelve recordings at both scales.

These are twelve paired 1080p laptop window replays per row with a
known phase order. Negative percentages mean lower error. The last
column counts clips with lower image / motion RMS. For NPU, the first
pair of columns compares against **Full GPU** and the second against
the **old NPU specialist**. The GPU uses Full in both. NPU uses every
integer reply. The full chains include their usual sharpening.

| Scale | Sampling | R3 | Image vs Full | Motion vs Full | Image vs own predecessor | Motion vs own predecessor | Wins vs Full |
|---|---|---|---:|---:|---:|---:|---:|
| 2× | single | GPU | +1.00% | −2.28% | +1.00% | −2.28% | 1 / 10 |
| 2× | single | NPU | +1.30% | −3.40% | −2.98% | −12.23% | 0 / 12 |
| 2× | jitter | GPU | −5.88% | +0.97% | −5.88% | +0.97% | 12 / 2 |
| 2× | jitter | NPU | −5.78% | +0.42% | −6.69% | −3.11% | 12 / 5 |
| 1.5× | single | GPU | −2.84% | −0.08% | −2.84% | −0.08% | 12 / 6 |
| 1.5× | single | NPU | −2.46% | +0.86% | −0.62% | −0.54% | 12 / 3 |
| 1.5× | jitter | GPU | −5.62% | +0.35% | −5.62% | +0.35% | 12 / 3 |
| 1.5× | jitter | NPU | −5.48% | +0.50% | −5.89% | −0.40% | 12 / 3 |

**Which part improved?** Run each old network through R3 reconstruction,
with the same history, guard rails and sharpness as its replacement.
The old NPU replies stay byte-identical. Detail is high-frequency
contrast aligned with truth in percentage points. Higher contrast
may include overshoot. VMAF NEG is a point change.

| Scale | Sampling | R3 | Image | Motion | Detail | NEG | Lower image / motion |
|---|---|---|---:|---:|---:|---:|---:|
| 2× | single | GPU | +1.76% | +0.81% | +1.73 | +0.52 | 0 / 2 |
| 2× | single | NPU | −1.44% | −11.40% | −8.23 | −1.48 | 7 / 12 |
| 2× | jitter | GPU | +0.72% | +1.44% | +2.46 | +0.61 | 1 / 1 |
| 2× | jitter | NPU | −0.24% | −3.37% | −1.79 | −0.35 | 7 / 12 |
| 1.5× | single | GPU | −3.89% | +2.03% | +9.50 | +2.93 | 12 / 1 |
| 1.5× | single | NPU | +0.88% | +2.26% | +4.63 | +1.15 | 6 / 4 |
| 1.5× | jitter | GPU | −0.56% | +2.20% | +5.86 | +1.32 | 12 / 0 |
| 1.5× | jitter | NPU | +0.08% | +1.24% | +3.74 | +0.64 | 9 / 0 |

The 2× GPU still needs work on spatial accuracy. The old network wins
that comparison under the same reconstruction even though the new one
has more aligned contrast. For NPU at 2× the lower motion error costs
detail. At 1.5× both networks gain aligned contrast but lose stability.

**What does adding jitter buy?** Switching from raw to four-phase
input on the same R3 route at 2× lowers image / motion error by
10.51% / 3.05% on GPU and 10.72% / 2.49% on NPU. Both improve motion
in seven clips. At 1.5× image / motion error increases 5.44% / 14.55%
on GPU and 5.10% / 13.54% on NPU. Only three clips improve in motion
on each. These inputs are filtered resamples with known references.
The native gallery compares two reconstructions of an already jittered
input and cannot answer this question.

Add `--placement` to the commands below. The [R3 measurements](evidence/temporal/panel-placement-26.json)
retain every release score, padded input, label, worker reply and
correspondence from the original comparison. The 192 new runs use
the R3 kernels and the same fixed-order controls. The extra 24-pixel
inset leaves the direction of every first-table mean unchanged.
The motion metric uses reference matches. The table excludes
phase-detection failures, hardware deadlines and missed NPU replies.

## Original comparison before the surface revisions

**Keep Lab 13 Full as a 2× test for both new networks.** At 2×, the
current NPU model reduces single-frame image and motion errors in all
12 recordings compared to the old NPU specialist. Against the old GPU
specialist, both current routes gain in motion and video scores but lose
on single-frame image error. The 1.5× and 2× results differ enough that
a single average hides the tradeoff.

### Comparing each complete path with its predecessor

Each row is the mean of paired changes over twelve clips from Skyrim
and Ace Combat 7. Lower luma RMS and estimated motion RMS are better.
VMAF and its negative enhancement gain variant (NEG) are point changes,
higher is better. The last column counts clips with lower error. All
NPU comparisons use integer inference with every response available.

| Scale and sampling | Route | Image | Motion | VMAF | NEG | Lower image / motion |
|---|---|---:|---:|---:|---:|---:|
| 2× single | GPU | +1.15% | −1.83% | +2.56 | +0.92 | 1 / 10 |
| 2× single | NPU | −2.83% | −11.84% | +0.79 | +0.23 | 12 / 12 |
| 2× jitter | GPU | −5.34% | +1.23% | +2.54 | +2.16 | 12 / 2 |
| 2× jitter | NPU | −6.16% | −2.86% | +1.55 | +1.58 | 12 / 8 |
| 1.5× single | GPU | −2.70% | +0.31% | +3.88 | +2.33 | 12 / 5 |
| 1.5× single | NPU | −0.45% | −0.12% | +3.14 | +1.69 | 9 / 5 |
| 1.5× jitter | GPU | −5.23% | +0.31% | +0.88 | +1.20 | 12 / 3 |
| 1.5× jitter | NPU | −5.49% | −0.42% | +0.62 | +1.04 | 12 / 3 |

At 1.5× with jitter the NPU mean motion change comes largely from one
turn in Ace Combat 7 (−12.0%). The median is **+1.39%**. A different
flight gets 5.2% worse. Against Full at 2×, the current single-frame
NPU wins 0 of 12 in image error (+1.46%) and 12 in motion (−2.95%).
It gains 2.75 VMAF and 1.13 NEG. The two different opponents matter.

### Holding reconstruction and history fixed

Use the same filter, bounds, phase, history and display settings for
each pair. The NPU comparison sends the *same* Lab 13 residual bytes
through both versions of the filter to separate the filter change
from the network change. The second table compares the current model
to the old model under the current filter. Both routes use 0% extra
single-frame sharpening and a 20% jitter display setting here. The
release uses 20% in both modes in the first table.

| Scale and sampling | Route | Image | Motion | VMAF | NEG | Lower image / motion |
|---|---|---:|---:|---:|---:|---:|
| 2× single | GPU | +1.80% | +0.94% | +2.21 | +0.50 | 0 / 1 |
| 2× single | NPU | −2.31% | −12.58% | −1.18 | −1.50 | 10 / 12 |
| 2× jitter | GPU | +0.73% | +1.52% | +1.48 | +0.64 | 1 / 1 |
| 2× jitter | NPU | −0.64% | −3.90% | −0.09 | −0.34 | 8 / 12 |
| 1.5× single | GPU | −3.91% | +2.02% | +4.49 | +2.89 | 12 / 1 |
| 1.5× single | NPU | +0.34% | +1.23% | +2.59 | +1.11 | 7 / 4 |
| 1.5× jitter | GPU | −0.56% | +2.28% | +2.26 | +1.36 | 12 / 0 |
| 1.5× jitter | NPU | −0.06% | +1.08% | +1.40 | +0.67 | 9 / 1 |

At 2× the GPU jitter improvement over the complete Lab 13 path comes
from the filter. The specialist itself achieves lower error under that
filter. The new network has more aligned high-frequency contrast
(+2.49 points) and better video scores. At 1.5×, the present NPU
network barely changes image error with jitter and loses in motion.

**Should I enable jitter?** Against the same current route in single-frame
mode, 2× jitter lowers image / motion error by 10.12% / 3.26% on GPU and
10.33% / 2.70% on NPU. Only seven clips on each improve in motion.
At 1.5× the errors rise by 5.70% / 14.03% and 5.36% / 13.01%.
Keep it optional, especially on softly filtered pictures. The
[source tests](SOURCES.md) vary the actual projection and coverage.

## How the comparison works

The [ordinary recording sweep](RECORDINGS.md) ends at 720p, where
Lab 13 only uses Grid Lite on NPU. Its special NPU graphs require a
1920 × 1080 target. To test those exact graphs, reuse the very same
input bytes and reference correspondences. Reflect the edges outside
the window to make the 1080p chain select its specialist.

| Input | Padded input | Added on each side / top | Scored output window | Left / top in output |
|---|---|---|---|---|
| 640 × 360 | 960 × 540 | 160 / 90 | 1280 × 720 | 320 / 180 |
| 852 × 480 | 1280 × 720 | 214 / 120 | 1278 × 720 | 321 / 180 |

Even input offsets preserve the folded two-pixel grid. Extract the
central output without resampling. The 1278-wide reference trims a
column on both sides. Excluding another 24 output pixels at each edge
and requiring both ends of a motion match inside that margin changes
each mean error delta in the first table by less than 0.13 percentage
points. That check reduces the influence of the reflected boundary.

These are resampled game windows with 720p detail. All pixels, including
the HUD, move with the registered jitter offsets. Both sides know the
phase. There are 592 frames in the twelve sources, 424 scored per
scale and mode. The 288 laptop replays check the frame order and start
scoring at frame 14 with frame 13 as the predecessor. The motion
estimate follows accepted reference matches. Native game projection,
phase detection, live reply coverage and frame pacing remain separate
questions.

For the replay commands see the [worker and window instructions](../temporal_bench/README.md#qualifying-spatial-defaults)
and [same-filter control](../tests/resolve/network_control.py).
The [paired records](evidence/temporal/panel-26.json) include the
registered inputs, plan and quantization digests, replies, full displays,
extracted outputs, scored tails and phase traces. Recompute from ZeroSR
with the following commands.

~~~sh
for ref in release common full gpu single
do
  python3 temporal_bench/panel_pairs.py measurements/evidence/temporal --control "$ref"
done
~~~

Add `--clips` to see the individual differences. The last two error
columns use the tighter crop.
