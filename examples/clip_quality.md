# Short clip verification

[Examples](README.md) · [Replay tool](clip_quality.py) · [Tests](test_clip_quality.py) · [OpenMW measurements](clip-quality.json)

This tool checks whether the sequence used for a quality comparison reproduces a saved run. It first records scores with the scalar renderer’s `score` command. Then it uses `generate` with only the real endpoints, puts those endpoints back in the right slots and checks the result against the saved scores.

## Run a comparison

Use Python 3.11 or newer, NumPy and a C++17 compiler. Run from the repository root on Linux or WSL. Supply a 16:9, tightly packed RGBA8 file at 1280 × 720 or 1920 × 1080. Keep alpha opaque. The example needs at least 21 full 720p frames. Use a new file name for each saved run.

```sh
mkdir -p build
g++ -O3 -std=c++17 -pthread -DRESIDENT_HEIGHT=720 examples/footage.cpp -o build/footage
python3 -B examples/test_clip_quality.py
python3 -B examples/clip_quality.py record build/footage input.rgba build/test.json --gap 4 --frames 20
python3 -B examples/clip_quality.py verify build/footage input.rgba build/test.json --gap 4 --frames 20
```

The default compares 63 with 64. `--candidate N` selects N−1 and N for N from 44 through 64. For 1080p, compile a separate binary with `-DRESIDENT_HEIGHT=1080` and add `--height 1080` to both commands. The script never modifies the source file. It holds both comparison windows in memory, so use short windows at 1080p.

### Frame order

`--frames` counts displayed frames. It must exceed the gap and can be at most 37. The input must extend through the real endpoint that closes the final interval. Frame numbers start at zero.

| Requested window | Gap | Real endpoints needed | Displayed real / generated |
|---|---:|---|---:|
| 0–19 | 2 | 0, 2, …, 20 | 10 / 10 |
| 0–19 | 3 | 0, 3, …, 21 | 7 / 13 |
| 0–19 | 4 | 0, 4, …, 20 | 5 / 15 |
| 0–20 | 4 | 0, 4, …, 20 | 6 / 15 |

For ×4, a 20-frame window ends with the prediction at frame 19. Frame 20 closes that interval but stays out of the scores. Asking for 21 frames includes the real endpoint at frame 20. A 24-frame window at ×4 needs 25 source frames.

### Verification and scores

The receipt identifies the input prefix including the closing endpoint, the executable and the settings. Rebuilding the executable can change its hash. Keep the original binary to verify a receipt. Each generated slot must reproduce the sum of absolute RGB differences, the number of severe pixels and the exact number of pixels differing between modes. The tool compares those counts before computing an optional sequence metric. The hashes in the output let you check pixel identity separately.

* `rgb` is the mean absolute channel error out of 255 across **generated frames only**. `b64` is the percentage of generated pixels where any channel is off by at least 64.
* `changed` counts generated frames with any RGB difference between modes. `pixels` counts differing pixel positions across those frames.
* `sha256` and `reference` cover all displayed RGB frames in order, including real frames. `input_sha256` covers the required RGBA source prefix. These hashes have different inputs from the [gallery stream hashes](../docs/progress/measurements.json).

## OpenMW windows

The [mode 64 gallery](../docs/progress/README.md#mode-64-on-openmw) uses the scalar desktop build from `7ba9e61e` (GCC 13.3 on x86-64 Linux). We used that same executable and the first 21 frames of each 720p input. We checked the hash of each full 24-frame recording before extracting the window. The replay matched the saved integer scores for all 85 generated slots. The [measurements](clip-quality.json) include the renderer and input hashes, the displayed RGB hashes and the individual frame totals.

Each row compares **mode 63 → mode 64** on frames 0–19. The RGB column covers only the generated slots. The two patch scores include the real frames. Higher patch scores and lower RGB error are better. A dash means the displayed sequences matched byte for byte and we skipped the model.

| Route | Changed / generated | RGB error | Mean patch score | Worst patch score |
|---|---:|---:|---:|---:|
| Wheel ×2 | 7 / 10 | 2.98090 → 2.73344 | 92.45960 → 93.52092 | 81.06981 → 81.35630 |
| Drum ×4 | 12 / 15 | 1.54043 → 1.31691 | 91.62922 → 93.88777 | 82.29652 → 85.69236 |
| Dive ×4 | 9 / 15 | 4.31961 → 4.31783 | 56.84755 → 56.88289 | 25.46494 (same) |
| Heel ×4 | 0 / 15 | 13.95170 (same) | — | — |
| Skiff ×4 | 0 / 15 | 0.94242 (same) | — | — |
| Wheel ×4 | 0 / 15 | 26.67386 (same) | — | — |

Wheel ×2 has ten generated frames here. The full gallery includes an eleventh at frame 21, so its average differs. The ×4 windows include all 15 generated frames from each gallery run. Wheel ×4 repeats the same three false cuts in both modes.

### Local error

The following table takes the worst complete 32 × 32 tile in each displayed frame. Both columns report model error, so lower values are better.

| Route | Mean of frame maxima | Largest frame maximum |
|---|---:|---:|
| Wheel ×2 | 153.20280 → 152.48382 | 424.88293 → 424.87100 |
| Drum ×4 | 142.66788 → 145.77088 | 394.88711 → 395.38936 |
| Dive ×4 | 436.13794 → 436.33727 | 1486.35923 → 1486.35923 |

On Drum ×4 the mean patch score rose by 2.26 points, yet the mean of the worst tile errors went up by 3.10. The [rigging comparison](../docs/progress/README.md#ebonheart-rigging) shows a detail that improved on frame 6. The table covers the entire window and does not identify the location of the worst tile.

### Dive regressions

On Dive ×4, mode 64 changed 1,373 pixel positions across the 15 generated frames. Total absolute RGB error fell on frames 1, 2 and 5 and rose on **3, 6, 7, 9, 10 and 11**. Most of the improvement came from frames 1 and 5. The severe pixel count fell by 290 across the window. Frame 9 illustrates the difference between the two measures. It had one fewer severe pixel while its total absolute error rose by 1,307.

Even on frame 1, the [Balmora HUD crop](../docs/progress/README.md#balmora-hud-edge) got worse. Its RGB error rose from 7.8591 to 7.9304 while error across the whole frame fell.

In the JSON, `generated_slots` lists each generated frame’s position in the displayed sequence, the absolute error sums (`abs63`, `abs64`), severe pixel counts (`large63`, `large64`) and the number of differing pixels (`changed`). Divide an error sum by 2,764,800 (1280 × 720 × 3) for that frame’s RGB error. The tests recompute these totals from the JSON without the recordings.

### Optional sequence metric

The command line verifies the pixel scores offline. It leaves the sequence fields blank. For the table we used a separate CPU installation of CGVQM 5 with PyTorch 2.8.0, two threads and a single 20-frame window. The metric saw 16 patches of 320 × 180 pixels each with no padding. The recordings, metric wrapper and weights are outside this repository.

* `qmean` and `qmin` equal 100 minus the mean and largest patch errors, respectively. For `left`, `middle` and `right` we subtract the mean error in the first column, the two middle columns or the last column from 100.
* `worst32` and `mean32` measure local errors. For each frame we took the highest mean error across complete 32 × 32 tiles. These fields give the maximum and mean of those 20 values. Lower is better. The bottom 16 rows sit outside the tile grid and still count in the patch and RGB scores.
* To supply that metric in Python, call `run` with `action="verify"` and `evaluate=your_function`. The callback receives `(reference, rendered)` as two contiguous `uint8` arrays with shape `(frames, height, width, 3)`. It returns an iterable containing one item, `(5, [qmean, qmin, worst32, mean32, left, middle, right])`. It runs once per mode only when the rendered RGB differs.

Compare the two modes on the same route and gap. The number of real frames changes with the gap. These short windows give no device timings or evidence of which differences people can see.
