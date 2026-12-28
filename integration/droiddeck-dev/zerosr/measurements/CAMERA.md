# What later game samples can tell us · 26 December 2026

**Keep full correction on both routes.** On actual 720p game inputs,
some Lab 13 single-frame outputs predict the next low-resolution
sample better. That test can pick the wrong 1080p picture. On **all
24** deliberately softened calibration inputs the old GPU won the
prediction and the new GPU won the reference comparison, including on
the exact regions used for prediction. Reducing the new correction
also improves the prediction while sacrificing detail.

The four-phase results look stronger. With the original camera
offsets, both new routes beat the corresponding Lab 13 release in
next-sample agreement on **63/63** pairs each. Most of the gain
comes from the history filter. For the cost and benefit of enabling
jitter in motion, use the [moving cameras](SOURCES.md) and
[recording replays](RECORDINGS.md) alongside this test.
See [the grid and grain tests](SURFACES.md) for two visible defects
that next-sample agreement missed.

## Unmodified game samples

The screen saw 40 archived 1280 × 720 RGSS4 bursts of at least 32
consecutive frames. It kept 13 from Skyrim and eight from Ace Combat 7.
Within each recording it tested 24-draw windows at four-frame intervals,
choosing the first with the largest number of stable 8 × 8 tiles. At
least 16 tiles must qualify. The two parts of the interval must show
both a repeatable shift and the expected sign and rotation of that
shift. See [the screen and sampling rules](../temporal_bench/camera_samples.py).

All routes saw the same bytes. The three inputs were the complete
1280 × 720 picture, a 1136 × 639 crop and a 960 × 540 crop. Cropping
preserves the original samples and narrows the field of view. Each
ran to 1920 × 1080. The common screen used the same sites on all three.
Skyrim views were very similar and contributed 2,956–3,172 qualifying
tiles per burst. AC7 contributed 27–590. These include runway and trees
as well as parts of aircraft. The estimates describe the selected
regions. They cannot establish the ranking on moving geometry or the
whole screen. Treat repeated views and the three crops as correlated.

**Single** treats the original shifted picture as an ordinary image.
It knows no offsets and uses no past frames. **Jitter** receives the
correct offsets. Both stop after frame 22. Neither ever sees frame 23.
Earlier draws did sample the same four phases. The selection screen
uses all 24 inputs, including frame 23. This is a conditional consistency
test. It does not provide a clean unjittered game exposure.

For each display frame 15–22, reconstruct the luma at the next draw's
sample positions and measure its RMS discrepancy with that draw. The
luma weights are ¼, ½, ¼. Account for the current projection on the
single-frame display and for the centred output in the history case.
The disjoint cycle control samples all four phases at frames 20–23
from each display at 15–18. The last control uses only display 22 and
input 23. Lower is better. Each percentage averages per-burst, per-size
changes from the same Lab 13 route, weighting each pair equally.

| Game | Mode | New route | Next | Disjoint cycle | Last | Next with common filter |
|---|---|---|---:|---:|---:|---:|
| Skyrim | Single | GPU | +1.54% | +1.95% | +1.56% | +2.97% |
| Skyrim | Single | NPU | −2.49% | −2.26% | −2.56% | −1.08% |
| Skyrim | Jitter | GPU | −16.61% | −13.60% | −18.22% | −0.77% |
| Skyrim | Jitter | NPU | −17.56% | −14.66% | −18.88% | −1.39% |
| AC7 | Single | GPU | +8.98% | +10.39% | +8.03% | +8.47% |
| AC7 | Single | NPU | +7.67% | +8.32% | +6.96% | +6.22% |
| AC7 | Jitter | GPU | −10.07% | −7.98% | −9.17% | +1.30% |
| AC7 | Jitter | NPU | −10.85% | −8.85% | −10.03% | +0.46% |

The sampling filter matters. Bilinear in place of Lanczos 3 changes
Skyrim single GPU to −1.23% and AC7 single GPU to +4.67%. All 126
jitter pairs still favour the new release paths. At 2× alone, Lanczos 3
favours Lab 13 Full on single GPU by 2.90% in Skyrim and 11.27% in AC7.
See [Lab 13 on resampled game windows](PANEL.md) for the separate
2× comparison with a high-resolution target.

Vulkan ran on the laptop. Both NPU routes use the corresponding host
worker calculations and all replies arrive. The old NPU uses both
exact-ratio specialists and the general path at the intermediate size.
Single-frame display sharpening is 20% on the Lab 13 release, C9 and
FSR 1, and 0% on the new paths. History uses 20%. In the last column
both generations use the new reconstruction, sharpening and history
rules. The replay checks phase and all 23 dispatches or aligned
corrections, with 16 locked draws for each temporal run. The original
capture may have had a different lock state.

## Calibration with real unjittered inputs

Freeze eight generated worlds, then render each at the three source
sizes. Supply one direct sample, a resolved 2 × 2 exposure or that
exposure softened by a separable [1, 6, 1] / 8 filter. Extend the edge
and round on each pass. This soft input differs from the blur in the
[moving test](SOURCES.md). Render an independent 64-sample 1080p
reference for the centre and each shifted projection. The centred
single-frame trial also receives a genuine unjittered low-resolution
input. The history run repeats four shifted pictures for 23 draws and
uses the last complete set of phases, in order 20, 21, 22, 19.

Each cell gives the change in full-picture luma RMS over 24 paired
conditions. The first four columns compare to the corresponding
Lab 13 release. The last two switch jitter on relative to the new
route's own centred single frame. All scores here use the centred
1080p reference. The three sizes per world share content.

| Input | Single GPU | Single NPU | Jitter GPU | Jitter NPU | Enable jitter GPU | Enable jitter NPU |
|---|---:|---:|---:|---:|---:|---:|
| Direct | −2.97% | −6.80% | −4.61% | −5.26% | −22.54% | −20.74% |
| Coverage | −3.34% | −5.23% | −7.31% | −7.89% | −22.18% | −20.87% |
| Soft | −4.83% | −6.40% | −1.34% | −1.70% | −4.90% | −3.21% |

The reversal on soft single GPU also holds with the actual **shifted**
projection. Next-sample discrepancy rises 3.27% against Full. Error
against the corresponding shifted 1080p picture falls 4.87% over the
whole image and 4.99% on the selected sites alone. On NPU the two
rankings disagree in 15 of 24 cases. Even the 64-sample reference has
nonzero error predicting input taps. The shifted and centred controls
isolate projection error from this mismatch between objectives.

## Strength and motion

Halving model correction improved next-sample agreement in all 63
game pairs on both routes. In AC7 the improvement was 7.18% on GPU
and 7.90% on NPU compared with full strength. The same change raised
the genuine centred 1080p error on soft inputs by 4.89% and 6.03%.

On the [24 moving trajectories](SOURCES.md) these are changes in
image / motion error from **full correction** with no additional
sharpening. Each input family has the same positions and output
references across strength levels. The native control resamples a
single unfiltered output-resolution exposure.

| Input | GPU 50% | GPU 75% | NPU 50% | NPU 75% |
|---|---:|---:|---:|---:|
| Direct | +0.89 / +1.65 | +0.12 / +0.63 | +2.13 / +3.78 | +0.61 / +1.60 |
| Coverage | +1.82 / −1.20 | +0.41 / −0.95 | +2.32 / −0.27 | +0.53 / −0.55 |
| Soft | +6.32 / −3.70 | +2.51 / −3.13 | +7.50 / −3.54 | +2.93 / −3.18 |
| Native | −0.79 / −0.35 | −0.91 / −0.41 | −0.19 / +0.96 | −0.75 / +0.17 |

Three-quarter strength has a case for pre-resampled material. Lower
strength hurts motion on every direct trajectory. A single default
should protect directly rendered detail and keep sharpening independent.

## Reproduction

The [replay and snapshot instructions](../temporal_bench/README.md#checking-a-recorded-projection-against-later-samples)
cover input preparation and scoring. For the snapshots use the texture
patch in `spatial/pairs.py` with seeds 58271 + 37 × i for i from 0 to 7,
cycling mix, town, forest, scrub, with `rest`, `wind=0` and `snapshot=1`.
Render `rgss2` at twice the input dimensions for the coverage resolve.
Use `off` for the centred sample. The maintained renderer reproduced
all source and reference bytes. Twelve moving checks with the switch
omitted or off matched the previous renderer for input, labels, high
reference, motion and IDs.

The archives keep scores and hashes, excluding private game pixels.
From the ZeroSR directory, recompute the paired changes as follows.

```sh
python3 temporal_bench/camera_pairs.py
python3 temporal_bench/camera_pairs.py --base common
python3 temporal_bench/camera_pairs.py --size 960x540
python3 temporal_bench/camera_pairs.py --method bilinear
python3 temporal_bench/camera_controls.py
python3 temporal_bench/camera_controls.py --base spatial
python3 temporal_bench/camera_controls.py --base strength
```

[Originals](evidence/temporal/camera-26.json) bind the source hashes,
screen counts, timing labels, worker data, executors and output digests
for 945 replays. [Strength controls](evidence/temporal/camera-strength.json)
and [calibration](evidence/temporal/camera-truth.json) name that archive
by SHA-256. [Moving controls](evidence/temporal/strength-26.json) bind
480 additional runs to the earlier camera data, scorer and worker.
