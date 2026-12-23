# OpenMW frame comparisons

[**Mode 70 midpoint sampling**](substep/README.md) · [Five interactive regions](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/mode-70-substep/Neuron-Substep-70.html) · [Reproduce the paired comparison](../../examples/clip_quality.md#comparing-modes-69-and-70)

In Retrace 11 the mean error falls while a few edges get worse. On Heel 17 a small patch accounts for the largest loss in this set. The results include all 121 images and a separate test on a 120 fps F1 recording.

[**Midpoint errors by pixel**](changes/README.md) · [Offline viewer](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/midpoints-v1/Neuron-Midpoints.html) · [Full-frame CSV](changes/pairs.csv)

The viewer compares modes 64 through 68 against the same hidden frame. In Orbit 7, try **Largest loss** and **Show error ×4** to inspect a branch where mode 65 loses detail even as the frame average improves.

[**120 fps F1 recording**](reference/README.md) · [Interactive results](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/reference-v1/Neuron-F1.html) · [Score your own recording](../../examples/clip_quality.md#measuring-a-recording)

[**Modes 67–69 on recorded gameplay**](camera-study/README.md) · [Camera shake](camera-study/README.md#camera-shake) · [Simulator cycles](camera-study/README.md#mode-68-simulator-cycles)

[**Mode 69 camera timing**](clock/README.md) · [Offline viewer](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/mode-69-clock/Neuron-Clock-69.html) · [Run the comparison](../../examples/clip_quality.md#camera-timing)

[**Modes 66 to 68 on OpenMW**](turns/README.md) · [Offline viewer](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/mode-68-gallery/Neuron-Turns-68.html) · [Compare midpoint baselines](../../examples/clip_quality.md#midpoint-baselines)

[**32 × 32 patch errors**](grid/README.md) · [Offline patch viewer](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/grid-66-replay/Neuron-Patches-66.html) · [Replay commands](../../examples/clip_quality.md#grid-measurements)

[**Modes 65 and 66**](seams/README.md) · [Download the mode 66 comparison](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/mode-66-gallery/Neuron-Mode-66.html)

[ZeroFG Neuron+](../../README.md) · **[Download the earlier viewer through mode 65](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/mode-65-gallery/Neuron-Mode-65.html)** · [Pair decisions](decisions.json) · [Measurements and hashes](measurements.json)

For [recorded gameplay and cadence](midpoints/README.md) or [guided and dense motion](midpoints/flow.md), see the mode 66 studies. For [square boundaries, changing HUD elements and 38 recordings](mode-63-study.md), see the separate replay study. The examples below use OpenMW.

At Khuul, mode 62 used camera projection for all 11 pairs at ×2. At ×4 the camera rotated twice as far between inputs. The estimator used local motion or repeated an input frame on all five pairs. It marked three as cuts.

These desktop tests use OpenMW renders of *Morrowind* with a moving camera and a frozen world. The renderer receives only the two endpoints of each interval. The reference is the withheld game frame.

Each comparison shows the same 192 × 96 crop. Scores report mean absolute RGB error on a 0–255 scale. Lower is better. Frame numbers and pixel coordinates start at zero. The arrow connects the two input frames. The offline viewer includes three generated frames per location.

## Mode 65 on OpenMW

[Download the offline viewer](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/mode-65-gallery/Neuron-Mode-65.html) · [Per-frame scores](frame-scores-65.json) · [Camera and HUD logic](../algorithm.md#mode-65-camera-and-overlay-checks)

The first two locations in the viewer are from **the same frame**. The renderer receives frames 8 and 12 and interpolates frame 10. On Heel, the camera turns rapidly past rigging. Mode 65 restores part of the central mast but puts dark structure where the left edge should show open sky.

### Mast and rigging

Heel ×4 · frame 10 · (256, 192). Mean absolute RGB error fell by 38.07 levels. The broad gray shape at the left is still missing.

Mode 64 · 84.1090 | Mode 65 · 46.0384 | Reference
:---:|:---:|:---:
<img src="heel4-gain-10-64.png" width="300" alt="Mast, mode 64"> | <img src="heel4-gain-10-65.png" width="300" alt="Mast, mode 65"> | <img src="heel4-gain-10-truth.png" width="300" alt="Mast, withheld render">

### Sky at the left edge

Heel ×4 · frame 10 · (32, 320). Error rose by 31.25 levels. The reference shows a small part of the railing in the lower left. Both renders put a much larger silhouette in this area.

Mode 64 · 67.6900 | Mode 65 · 98.9447 | Reference
:---:|:---:|:---:
<img src="heel4-loss-10-64.png" width="300" alt="Sky, mode 64"> | <img src="heel4-loss-10-65.png" width="300" alt="Sky, mode 65"> | <img src="heel4-loss-10-truth.png" width="300" alt="Sky, withheld render">

### HUD sampling

Dive ×4 · frame 3 · (96, 600). Compare the dark square to the right of the HUD in mode 64. Mode 65 removes the square here. The fourth location in the viewer shows a small loss along the slot border in frame 9.

Mode 64 · 3.2607 | Mode 65 · 2.9652 | Reference
:---:|:---:|:---:
<img src="dive4-gain-3-64.png" width="300" alt="HUD, mode 64"> | <img src="dive4-gain-3-65.png" width="300" alt="HUD, mode 65"> | <img src="dive4-gain-3-truth.png" width="300" alt="HUD, withheld render">

### Measured frames

The [mode 65 gallery build](https://github.com/daniel-h-0/zerofg-neuron-plus/tree/mode-65-gallery) uses the 720p scalar renderer, GCC 13.3 on x86-64 Linux and research headers through `1958bf55`. It reproduced all six saved mode 64 stream hashes. The [measurement file](measurements.json) identifies the renderer binary, inputs and outputs. Each route used 24 real frames. The ×2 and ×4 schedules used 11 and five complete pairs respectively.

| Route | Frames | Mode 64 MAE | Mode 65 MAE | Lower / identical / higher | Fewer severe pixels |
|---|---:|---:|---:|---:|---:|
| Wheel ×2 | 11 | 2.62290 | 2.62290 | 0 / 11 / 0 | 0 |
| Heel ×4 | 15 | 13.95170 | 13.52826 | 6 / 9 / 0 | 39,933 |
| Dive ×4 | 15 | 4.31783 | 4.31465 | 12 / 0 / 3 | 115 |
| Drum ×4 | 15 | 1.31691 | 1.31691 | 0 / 15 / 0 | 0 |
| Skiff ×4 | 15 | 0.94242 | 0.94242 | 0 / 15 / 0 | 0 |
| Wheel ×4 | 15 | 26.67386 | 26.67386 | 0 / 15 / 0 | 0 |

Of 86 withheld frames, **18 improved, 65 matched byte for byte and three regressed**. All three regressions occurred on Dive. The number of pixels off by at least 64 in any RGB channel fell by 40,048. Wheel ×4 still had three false cuts. Each row uses the full generated frames, including edges.

On Heel, the camera residual dropped from 0.493 to 0.326 for the 8 → 12 pair. Both runs used local synthesis for that interval. The camera estimate can influence local search even when the renderer skips full projection. On Dive, projection and cut decisions stayed the same.

The four new locations come from an eight-pixel grid of 192 × 96 windows. For each of Heel and Dive we selected the largest fall and rise in crop MAE among generated frames with a generated neighbor on either side. These locations deliberately emphasize differences. The remaining eleven locations retain their earlier coordinates. In the viewer, **Δ ×8** displays absolute differences between the two selected outputs. Compare with **Reference** to judge whether an edge got better.

The frame scores list each pair start (`frame`), offset (`phase`), mode and camera decisions. `abs` sums absolute channel errors, `large` counts severe pixels and `changed` counts positions whose RGB differs from the first mode. Divide `abs` by 2,764,800 to obtain the frame MAE. The [short-window checker](../../examples/clip_quality.md) accepts `--candidate 65` for this comparison.

## Mode 64 on OpenMW

The [gallery build](https://github.com/daniel-h-0/zerofg-neuron-plus/tree/mode-64-gallery) uses the scalar 720p renderer at research revision `7ba9e61e` with GCC 13.3 on x86-64 Linux. It reproduced the complete mode 63 output hashes on all six runs. The two modes had identical camera acceptance, projection and cut decisions. They changed the sampled pixels on three runs.

| Route | Frames | Mode 63 MAE | Mode 64 MAE | Lower / equal / higher | Fewer severe pixels |
|---|---:|---:|---:|---:|---:|
| Wheel ×2 | 11 | 2.84786 | 2.62290 | 7 / 4 / 0 | 6,195 |
| Heel ×4 | 15 | 13.95170 | 13.95170 | 0 / 15 / 0 | 0 |
| Dive ×4 | 15 | 4.31961 | 4.31783 | 3 / 6 / 6 | 290 |
| Drum ×4 | 15 | 1.54043 | 1.31691 | 12 / 3 / 0 | 6,977 |
| Skiff ×4 | 15 | 0.94242 | 0.94242 | 0 / 15 / 0 | 0 |
| Wheel ×4 | 15 | 26.67386 | 26.67386 | 0 / 15 / 0 | 0 |

Of 86 withheld frames, 22 improved, 58 tied and six regressed. All six increases came from Dive. A severe pixel has at least one RGB channel off by 64 or more. The total fell by 13,462. Heel, Skiff and Wheel ×4 were byte-identical. Wheel ×4 still has three false cuts. The [OpenArena study](mode-64-study.md) measures the remaining grid errors separately.

[Short clip verification](../../examples/clip_quality.md#openmw-windows) repeats the comparison on frames 0–19. The shorter window lets a sequence metric see the original and generated frames together. The gallery table above includes all available generated frames.

### Ebonheart rigging

Drum ×4 · frame 6 · 4 → 8 · (576, 224). The dark lines cross the sky with fewer gaps. Two of the lines still merge near the right edge.

Mode 63 · 8.1037 | Mode 64 · 4.8402 | Withheld frame 6
:---:|:---:|:---:
<img src="drum-rig-6-63.png" width="304" alt="Ebonheart rigging, mode 63"> | <img src="drum-rig-6-64.png" width="304" alt="Ebonheart rigging, mode 64"> | <img src="drum-rig-6-truth.png" width="304" alt="Ebonheart rigging, game render">

### Balmora HUD edge

Dive ×4 · frame 1 · 0 → 4 · (960, 608). More dark specks appear on the slope just left of the overlay. The average error fell slightly over the sequence but rose here.

Mode 63 · 7.8591 | Mode 64 · 7.9304 | Withheld frame 1
:---:|:---:|:---:
<img src="dive-hud-1-63.png" width="304" alt="Balmora overlay and slope, mode 63"> | <img src="dive-hud-1-64.png" width="304" alt="Balmora overlay and slope, mode 64"> | <img src="dive-hud-1-truth.png" width="304" alt="Balmora overlay and slope, game render">

### Khuul bank

Wheel ×2 · frame 11 · 10 → 12 · (928, 608). The thin lines cross a textured bank. Compare the diagonal edges against the game render.

Mode 63 · 5.1355 | Mode 64 · 3.5785 | Withheld frame 11
:---:|:---:|:---:
<img src="wheel-bank-11-63.png" width="304" alt="Khuul bank, mode 63"> | <img src="wheel-bank-11-64.png" width="304" alt="Khuul bank, mode 64"> | <img src="wheel-bank-11-truth.png" width="304" alt="Khuul bank, game render">

### Crop selection

The [viewer](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/mode-64-gallery/Neuron-Mode-64.html) starts with these three new locations. We evaluated every complete 192 × 96 window on a 32-pixel grid. At ×4 we pooled each pair's three generated frames. At ×2 we slid a three-frame window across successive midpoints. We used the largest mean decreases on Drum and Wheel ×2 and the largest mean increase on Dive. These are selected extremes. The table above uses every generated pixel. The remaining eight locations keep the earlier coordinates and frame numbers.

## Mode 63 on the same routes

The [mode 63 build](https://github.com/daniel-h-0/zerofg-neuron-plus/tree/mode-63-gallery) reproduced all six mode 62 output hashes. We changed only the estimator selection. The table covers all 86 withheld frames across the six runs. The last two columns count intervals, once per pair.

| Route | Mode 62 MAE | Mode 63 MAE | Projected pairs, 62 → 63 | False cuts, 62 → 63 |
|---|---:|---:|---:|---:|
| Wheel ×2 | 2.84623 | 2.84786 | 11 → 11 | 0 → 0 |
| Heel ×4 | 13.95763 | 13.95170 | 1 → 1 | 0 → 0 |
| Dive ×4 | 5.27595 | 4.31961 | 1 → 3 | 0 → 0 |
| Drum ×4 | 1.54614 | 1.54043 | 5 → 5 | 0 → 0 |
| Skiff ×4 | 0.94242 | 0.94242 | 5 → 5 | 0 → 0 |
| Wheel ×4 | 26.67386 | 26.67386 | 0 → 0 | 3 → 3 |

**Dive ×4, Balmora.** The new search accepted the camera fit for intervals 0–4 and 8–12, in addition to 4–8. In the first interval, the diagonal seam across the upper wall appears twice in mode 62. Mode 63 keeps one seam and restores more of the texture. The narrow trim farther down the same frame has slightly higher error.

Mode 62 | Mode 63 | Withheld frame 2
:---:|:---:|:---:
<img width="288" src="dive-east-2-62.png" alt="Two diagonal seams on the upper wall"> | <img width="288" src="dive-east-2-63.png" alt="One seam with some remaining blur"> | <img width="288" src="dive-east-2-truth.png" alt="Original wall surface in Balmora">
17.5335 | 5.1805 | Upper wall at (0, 0)
<img width="288" src="dive-west-2-62.png" alt="Curved trim with a blurred edge"> | <img width="288" src="dive-west-2-63.png" alt="Trim under the camera fit"> | <img width="288" src="dive-west-2-truth.png" alt="Sharp trim in the original render">
5.4649 | 5.6094 | Trim at (384, 448)

We picked the largest decrease and increase in mean absolute RGB error across frames 1–3 on a 32-pixel grid of complete crops. Both selections come from the first pair. For the other six comparisons we kept the earlier coordinates. The viewer switches pairs without moving the selected frame. Skiff and Wheel ×4 match byte for byte between modes 62 and 63, including [the false cut at Khuul](#false-cuts-on-continuous-turns).

## OpenMW crops

The following six comparisons show the earlier modes. The [original viewer](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/mode-62-gallery/Neuron-Camera-Roll.html) remains available.

### Cable and roof alignment

**Khuul · cable** · Wheel · 720p ×2 · frame 9 · 8 → 10 · (264, 128)

Mode 61 repeats parts of the roof. Mode 62 resolves a single roofline and a continuous cable, but softens the branches.

Mode 61 | Mode 62 | Reference
:---:|:---:|:---:
<img width="288" src="wheel-61.png" alt="Khuul · cable, Mode 61"> | <img width="288" src="wheel-62.png" alt="Khuul · cable, Mode 62"> | <img width="288" src="wheel-truth.png" alt="Khuul · cable, Reference">
69.63 | 3.41 | target

### Block artifacts on the bow

**Dagon Fel · bow** · Heel · 720p ×4 · frame 14 · 12 → 16 · (96, 228)

Mode 61 breaks the bow into rectangular patches. Mode 62 preserves the curve but makes the left edge wider and more jagged than the reference.

Mode 61 | Mode 62 | Reference
:---:|:---:|:---:
<img width="288" src="heel-61.png" alt="Dagon Fel · bow, Mode 61"> | <img width="288" src="heel-62.png" alt="Dagon Fel · bow, Mode 62"> | <img width="288" src="heel-truth.png" alt="Dagon Fel · bow, Reference">
101.70 | 23.13 | target

### Roofline ghosting

**Balmora · turn** · Dive · 720p ×4 · frame 6 · 4 → 8 · (4, 96)

Mode 61 shows a second roofline through the wall. Mode 62 removes it but loses some texture at the joint.

Mode 61 | Mode 62 | Reference
:---:|:---:|:---:
<img width="288" src="dive-61.png" alt="Balmora · turn, Mode 61"> | <img width="288" src="dive-62.png" alt="Balmora · turn, Mode 62"> | <img width="288" src="dive-truth.png" alt="Balmora · turn, Reference">
20.39 | 7.27 | target

### False cut in mode 61

**Ebonheart · horizon** · Drum · 720p ×4 · frame 10 · 8 → 12 · (948, 260)

Mode 61 repeats the earlier frame, leaving the hull in a region that should show sky. Mode 62 recovers the horizon with some blur.

Mode 61 | Mode 62 | Reference
:---:|:---:|:---:
<img width="288" src="drum-61.png" alt="Ebonheart · horizon, Mode 61"> | <img width="288" src="drum-62.png" alt="Ebonheart · horizon, Mode 62"> | <img width="288" src="drum-truth.png" alt="Ebonheart · horizon, Reference">
131.79 | 0.40 | target

### Rail continuity, modes 46 and 62

**Dagon Fel · rails** · Skiff · 720p ×4 · frame 10 · 8 → 12 · (4, 272)

Mode 62 connects the horizontal rails near the left edge. Mode 61 already produced a similar result on this route.

Mode 46 | Mode 62 | Reference
:---:|:---:|:---:
<img width="288" src="skiff-46.png" alt="Dagon Fel · rails, Mode 46"> | <img width="288" src="skiff-62.png" alt="Dagon Fel · rails, Mode 62"> | <img width="288" src="skiff-truth.png" alt="Dagon Fel · rails, Reference">
17.35 | 4.75 | target

### False cut in mode 62

**Khuul · longer gap** · Wheel · 720p ×4 · frame 6 · 4 → 8 · (484, 620)

Mode 62 repeats frame 4 in place of frame 6. Neither mode reconstructs the timber correctly. Mode 62 has the larger error.

Mode 61 | Mode 62 | Reference
:---:|:---:|:---:
<img width="288" src="over-61.png" alt="Khuul · longer gap, Mode 61"> | <img width="288" src="over-62.png" alt="Khuul · longer gap, Mode 62"> | <img width="288" src="over-truth.png" alt="Khuul · longer gap, Reference">
30.00 | 119.70 | target

## False cuts on continuous turns

At ×2 the camera rolls about 24.5° between frames 8 and 10. Mode 62 uses the camera projection to reconstruct frame 9.

At ×4 the camera rolls about 49° between frames 4 and 8. The timber visible in frame 6 falls outside this crop in both input frames.

Khuul · input 4 | Withheld frame 6 | Input 8
:---:|:---:|:---:
<img src="over-input4.png" width="288" alt="Sky next to a roof"> | <img src="over-truth.png" width="288" alt="Timber in the center"> | <img src="over-input8.png" width="288" alt="The turn carries the timber out of view">

Neither mode used a camera projection for this pair. Mode 61 estimated local motion. Mode 62 marked a cut and repeated frame 4 byte for byte, leaving sky in place of the timber. Mode 61 also missed the timber but had lower error in this crop.

On Drum the camera rolls about 27.5° between frames 8 and 12.

Ebonheart · input 8 | Withheld frame 10 | Input 12
:---:|:---:|:---:
<img src="drum-input8.png" width="288" alt="The hull crosses the horizon"> | <img src="drum-truth.png" width="288" alt="The hull has moved past the crop"> | <img src="drum-input12.png" width="288" alt="The sky moves into view">

Mode 61 marked a cut and repeated frame 8 exactly. Mode 62 accepted the camera fit and recovered the horizon. The angles here describe individual sequences. The fit also depends on the lens, texture, contrast and occlusion.

## Full-frame results

Each row uses every generated frame over the entire 1280 × 720 image. The last two columns count pairs where the renderer used whole-frame projection or declared a cut. Both columns compare modes 61 → 62. All five routes are continuous.

| Route | Pairs | Mode 46 | Mode 61 | Mode 62 | Projected | False cuts |
|---|---:|---:|---:|---:|---:|---:|
| Wheel ×2 | 11 | 13.686 | 13.686 | 2.846 | 0 → 11 | 0 → 0 |
| Heel ×4 | 5 | 16.677 | 15.251 | 13.958 | 0 → 1 | 0 → 0 |
| Dive ×4 | 5 | 6.669 | 5.676 | 5.276 | 0 → 1 | 0 → 0 |
| Drum ×4 | 5 | 15.710 | 15.710 | 1.546 | 0 → 5 | 1 → 0 |
| Skiff ×4 | 5 | 1.940 | 0.942 | 0.942 | 5 → 5 | 0 → 0 |
| Wheel ×4 | 5 | 25.329 | 25.329 | 26.674 | 0 → 0 | 2 → 3 |

On Skiff, modes 61 and 62 both scored 0.942, down from 1.940 in mode 46. On Heel and Dive, mode 62 used whole-frame projection on one additional pair per route. The crops above come from those two pairs.

[ZeroSR uses the same rail for its 720p to 1080p test](https://github.com/daniel-h-0/ZeroSR/blob/main/docs/progress/README.md#rail-alignment). ZeroSR reconstructs the input instant at a higher resolution. Neuron+ estimates an intermediate instant at the input resolution.

## Camera, tile and cut decisions

* **Camera.** The [rotation search](../../bench/resident/adaptive/bank.h) checks its proposed motion on patches outside the fit. A good result lets [projection](../../bench/resident/adaptive/project.h) sample the two real frames for each output time. Fixed graphics get a separate check.
* **Tile boundaries.** Different parts of a moving object can end up with conflicting predictions. Within eight pixels of a join, the [border check](../../bench/resident/adaptive/stagger.h) can borrow a neighboring prediction when its samples agree. The bow example changes both the border check and the camera fit, so it cannot isolate their individual effects.
* **Cuts.** The [scene check](../../bench/resident/adaptive/change.h) looks for surviving structure before declaring a new scene. Repeating an endpoint can avoid drawing a blend across an edit. A false cut leaves an object several frames behind.

The [algorithm guide](../algorithm.md) covers the other motion paths. These desktop tests measure reconstruction error. [Thor results](../../RESULTS.md) apply to the builds and drivers listed there. Modes 62 and 63 still need on-device quality, timing and power measurements.

## Replay procedure

Each route supplies 24 top-down RGBA8 frames. At ×2 we provide 0, 2, …, 22 and score 11 intervening frames. At ×4 we provide 0, 4, …, 20 and score 15 intervening frames. We leave out trailing frames without a closing endpoint. The original six crops used [the mode 62 source](https://github.com/daniel-h-0/zerofg-neuron-plus/tree/f3f5e9c661698f411dcc7cc82e28d8d4a7f4f941) and GCC 13.3 on x86-64 Linux. From the repository root, use a fresh output path and a clip of your own.

```sh
mkdir -p build
g++ -O3 -std=c++17 -pthread -DRESIDENT_HEIGHT=720 examples/footage.cpp -o build/footage
build/footage score 1 1 4 63 64 < input.rgba > build/turns.csv
```

For ×2 replace the 4 with 2. Add the phase to the first input index to get the missing frame number. Divide `abs` by 2,764,800 for its RGB error. When comparing 62 first and 63 second, the scorer also checks pairs where neither camera fit is valid. Every changed pixel in those pairs must be inside the fixed display mask. The `valid` column means the camera passed a check. The `projected` column records whether the renderer used that fit for the entire image.

The [renderer](../../examples/footage.cpp) received only the endpoints via `generate 4 64` or `generate 2 64` for mode 64, with the last number changed for the controls. A second run with `score` reproduced the route errors. For the original six crops we searched 192 × 96 windows on a four-pixel grid inside a four-pixel margin for the largest decrease or increase in squared RGB error. The labels use absolute error. The viewer shows the chosen patch plus adjacent generated frames. At ×4 the three frames lie between the same endpoints. At ×2 they span three pairs.

Open [index.html](index.html) with its adjacent images or run `python3 docs/progress/pack.py Neuron-Mode-64.html` for a single file. The [recording player](../../examples/gameplay.md#compare-modes-61-and-62) covers six gameplay recordings.

## Modes that later ones contain

Intermediate modes are folded into modes **69** and **70**; their records remain for regression analysis and reproducibility:

| Modes | What they added | Archive |
|---|---|---|
| 67–68 | Wide camera turn/roll recovery and early exit for stalled fits | [Turns viewer](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/mode-68-gallery/Neuron-Turns-68.html) · [details](turns/README.md) |
| 65–66 | Low-overlap/overlay checks and seam blending between dual grids | [Mode 66](seams/README.md) · [patch viewer](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/grid-66-replay/Neuron-Patches-66.html) · [mode 65](README.md#mode-65-on-openmw) |
| 63–64 | Wide rolling-turn searches and fractional strip sampling | [Mode 64 study](mode-64-study.md) · [mode 63 study](mode-63-study.md) |
| 50–62 | Camera rotation, scrolling, parallax, repeating textures, steep/diagonal turns, roll, and cut checks | [Algorithm](../algorithm.md#mode-guide) · [results](../../RESULTS.md) |
| 39–49 | Stationary strokes, two-surface/cut separation, stripe disambiguation, overlay protection | [Midpoint viewer](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/midpoints-v1/Neuron-Midpoints.html) · [details](changes/README.md) |
