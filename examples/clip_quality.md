# Short clip verification

[Examples](README.md) · [Replay tool](clip_quality.py) · [Tests](test_clip_quality.py) · [OpenMW measurements](clip-quality.json)

## Measuring a recording

[Scanner](clip_reference.py) · [Scorer](clip_reference_score.py) · [Scan tests](test_clip_reference.py) · [Target isolation tests](test_clip_reference_score.py) · [F1 results](../docs/progress/reference/README.md)

Use Python 3.11 or newer with NumPy and OpenCV, plus `ffmpeg` and `ffprobe` on PATH. The scanner expects at least 20 seconds of 16:9, 8-bit limited-range BT.709 `yuv420p` video. It requires a reported frame count and an integral rate with zero-based, evenly spaced presentation timestamps. An independent frame count catches truncated input.

Run from the repository root on Linux or WSL. Set `VIDEO` to your recording. The study used 80,203 pictures. Replace `COUNT` with the independently checked number for your source. Use a new output directory on a filesystem that supports hard links.

```sh
OUT=$(mktemp -d)
COUNT=80203
python -B -m unittest discover -s examples -p 'test_clip*.py'
python -B examples/clip_reference.py "$VIDEO" "$COUNT" "$OUT/scan.npz"
clang++-18 -std=c++17 -O3 -ffp-contract=on -march=native -pthread \
  -DRESIDENT_HEIGHT=720 examples/footage.cpp -o "$OUT/f720"
python -B examples/clip_reference_score.py "$VIDEO" "$OUT/scan.npz" \
  "$OUT/f720" "$OUT/scores.csv" 69
```

For the exact F1 recording and the mode 69 command above, run `python -B examples/clip_reference_check.py "$OUT/scores.csv"` to verify the 176 published groups. The [checker](clip_reference_check.py) uses only the standard library. It expects this recording and this schedule.

Use `-DRESIDENT_HEIGHT=1080` together with `--height 1080` on the scorer for a 1080p run. Additional mode numbers after `69` score the same samples. The scanner can run separately on Windows. Pass the same recording and scan file to the Linux scorer. Both commands require new output filenames.

The scan retains source hashes, checksums and change statistics. The scorer verifies each 49-picture seek at original resolution before converting to RGBA. It sends only the real endpoints to the desktop renderer. Each CSV row gives the original source indices of one pair and one hidden target, the errors from the three controls and the generated picture, tracking statistics and hashes. No decoded images are saved by either command.

The first three schedules always run. They cover ×2 and ×4 at the original rate and ×2 at half rate. For a regular three- or four-picture rhythm, a separate ×2 pass samples one picture per group. Keep those results separate. Hidden pictures can reveal repeated frames after scoring, but cannot be used to select a prediction at runtime.

## Comparing modes 69 and 70

[Results](../docs/progress/substep/README.md) · [Recording comparison](clip_substep.py) · [Paired score tests](test_clip_substep.py)

For a 60 fps source, keep consecutive pictures in the decoded RGBA8 input. `--gap 2` selects just ×2. `--frames 30` displays the first 30 pictures in order, using frame 30 as the closing real endpoint. This takes 31 pictures in total. The [build and input instructions](#run-a-comparison) apply to both sizes.

```sh
python3 -B examples/clip_quality.py record build/footage input.rgba build/pair.json \
  --height 720 --gap 2 --frames 30 --candidate 70 --trace
python3 -B examples/clip_quality.py verify build/footage input.rgba build/pair.json \
  --height 720 --gap 2 --frames 30 --candidate 70 --grid
python3 -B examples/midpoint_changes.py build/footage input.rgba build/pair.json build/pair.csv
python3 -B examples/inspect_midpoints.py build/footage input.rgba build/pair.json build/pair.html \
  --pair 10 "Frame 11"
```

Use fresh filenames for each run. A candidate of 69 checks that modes 68 and 69 agree without timing input. For 70 the checks require unchanged camera and layer decisions and reject any difference on ×3 and ×4. A local HTML file embeds real input images. Share it only when you have permission to share those images.

To reproduce the F1 comparison, use the same variables and scan as in [Measuring a recording](#measuring-a-recording) with the current executable. The second command is specific to the published F1 schedule. It checks the 69 baseline against the earlier study, pairs each generated image with the same endpoints, and rejects any changed ×4 output.

```sh
python -B examples/clip_reference_score.py "$VIDEO" "$OUT/scan.npz" \
  "$OUT/f720" "$OUT/both.csv" 69 70
python -B examples/clip_substep.py "$OUT/both.csv" "$OUT/paired.csv"
```

For other recordings use the first command on its own. The scorer takes 49 pictures centered in each complete 20-second interval by default. Adding `--seconds 10` places centers at 5, 15, 25 seconds and so on. The two sets have no overlapping frames on the 120 fps recording. This option changes the window positions. It preserves the spacing of pictures inside each window. Keep the two runs separate.

## Camera timing

The [timed scorer](clip_clock.py) keeps a continuous sequence of real pairs. It compares mode 68, ordinary mode 69 and mode 69 with known source intervals. The separate adjacent-mode tool below covers 44 through 70 because an isolated pair cannot build acceleration history.

Build from the repository root on Linux or WSL. The scorer needs NumPy. Provide a tightly packed 1280 × 720 RGBA8 stream, top row first, with at least 24 consecutive frames. Use a 1080 build and `--height 1080` for 1920 × 1080.

```sh
g++ -std=c++17 -O3 -pthread -Wall -Wextra -Werror -DRESIDENT_HEIGHT=720 examples/footage.cpp -o footage
python3 -B examples/clip_clock.py ./footage input.rgba --schedule 2
python3 -B examples/clip_clock.py ./footage input.rgba --schedule 4
python3 -B examples/clip_clock.py ./footage input.rgba --schedule mixed
```

The tool hashes the first 24 frames and sends only the selected endpoints to the renderer. It assumes uniform 10 ms steps. Use this test on regularly sampled sequences. It checks the plain render against mode 68 and validates the pair trace before scoring withheld frames. See [schedules and results](../docs/progress/clock/README.md).

For a stream with measured sampling times, supply one positive decimal interval per pair in nanoseconds. For example, with six real frames use five lines. Each value must fit an unsigned 32-bit integer. The first number after `clocked` is the output factor.

```sh
./footage clocked 4 69 intervals.txt < endpoints.rgba > generated.rgba 2> decisions.csv
```

This writes three generated frames per pair in display order. The CSV lists the pair number, interval, camera projection, cut and acceleration decisions. Check the exit status before reading output. Missing, extra or invalid intervals fail the command. The [inline API](../bench/resident/present/link/INLINE.md#optional-source-timestamps) takes absolute timestamps and computes the difference itself.

## Adjacent modes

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

The default compares 63 with 64. `--candidate N` selects N−1 and N for N from 44 through 70. For 1080p, compile a separate binary with `-DRESIDENT_HEIGHT=1080` and add `--height 1080` to both commands. The script never modifies the source file. It holds both comparison windows in memory, so use short windows at 1080p.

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

## Midpoint errors by pixel

[CSV tool](midpoint_changes.py) · [Viewer builder](inspect_midpoints.py) · [Metric tests](test_midpoint_changes.py) · [Viewer tests](test_inspect_midpoints.py) · [OpenMW examples](../docs/progress/changes/README.md)

Run these commands from the repository root on Linux or WSL with Python 3.11 or newer, NumPy and the [desktop executable](#run-a-comparison). Supply at least 23 consecutive 1280 × 720 RGBA8 frames. For 1080p use the matching executable and `--height 1080` when recording. Choose new output paths.

```sh
python3 -B examples/clip_quality.py record build/footage input.rgba build/turn.json \
  --height 720 --gap 2 --frames 22 --candidate 65 --trace
python3 -B examples/midpoint_changes.py build/footage input.rgba build/turn.json build/changes.csv
python3 -B examples/inspect_midpoints.py build/footage input.rgba build/turn.json build/turn.html \
  --pair 6 "Frame 7" --pair 20 "Frame 21"
python3 -B -m unittest discover -s examples -p 'test_*midpoint*.py'
```

Each `--pair` gives the zero-based index of the **first input**, followed by a label. Pair 6 uses frames 6 and 8 to predict frame 7. Pair 20 needs real frame 22 to close the interval. Candidate 65 compares modes 64 and 65. Candidates 44 through 70 work with these adjacent ×2 traces. These traces have no timing input. Use the [timing tools](#camera-timing) to measure the source clock correction in mode 69.

Both tools check the executable, the decoded input prefix and the score trace. They give the synthesis process only the two endpoints of each pair. They verify the absolute error, squared error, severe pixel count and changed pixel count against the saved run. Keep the generated HTML private when your source is private. It embeds both full input images, the real middle frame and both outputs for each selected pair.

Open the HTML locally in a browser with `DecompressionStream` support. Choose **Change map** to see which areas moved closer to the reference. Click or drag to inspect a 96 × 96 area. The jump buttons look every eight pixels for the largest improvement, largest regression and highest remaining error in a square of that size. The table covers the whole image. The [downloadable examples](../docs/progress/changes/README.md) use smaller regions and label their scope.

### CSV fields

One row covers one hidden midpoint. `frame` identifies the earlier endpoint and `target` is the held-back frame. `rgba` and `renderer` are SHA-256 hashes. The published CSV adds `scene`. Counts cover all pixels, including cuts and unchanged output.

| Fields | Meaning |
|---|---|
| `absolute`, `squared` | Sums over all RGB channels for each mode. Divide by three times the pixel count for MAE or MSE. |
| `changed`, `better`, `worse` | Pixels where RGB differs between modes, then counts with lower or higher summed absolute RGB error. A changed pixel can tie. |
| `saved`, `spent` | Separate sums of decreases and increases in absolute error. Their difference equals the drop in `absolute`. |
| `severe`, `repaired`, `introduced` | A severe pixel misses by at least 64 in any channel. Repaired and introduced count crossings out of and into that set. |
| `edge` | Sum of absolute jumps in signed brightness error where the reference brightness changes by at least 96. |
| `grid0`, `grid16`, `interior` | Sums of squared jumps at 32-pixel boundaries, halfway between boundaries, and everywhere else. |
| `temporal` | Sum of absolute differences between signed brightness errors at the same coordinates in successive midpoints. Empty on the first pair. |

Brightness here is `R + 2G + B` without division. Error is output minus reference. Spatial sums use horizontal and vertical neighbors. The three grid groups contain different numbers of neighbors. Compare the same group across modes, or divide each by its own sample count. A rise at a boundary alone does not identify the cause. The temporal measure includes motion and has no motion compensation.

## Midpoint baselines

[Gameplay results and sampling intervals](../docs/progress/midpoints/README.md) compare modes 65 and 66. Use `--candidate 66` and `--frames 37` in both commands below to score one 37-frame window at the same spacing.

Use [clip_midpoints.py](clip_midpoints.py) for a gap of two. The renderer needs no computer vision library. The measurement step uses NumPy and OpenCV with `calcOpticalFlowPyrLK`. Run the [tests](test_clip_midpoints.py) in the same environment.

```sh
python3 -B examples/clip_quality.py record build/footage input.rgba build/mid.json --gap 2 --frames 23 --candidate 68 --trace
python3 -B examples/clip_quality.py verify build/footage input.rgba build/mid.json --gap 2 --frames 23 --candidate 68
python3 -B examples/clip_midpoints.py input.rgba build/mid.json
```

For a 23-frame window, the renderer sees frames 0, 2, …, 22. The eleven hidden frames supply the references. `frame` in each output row is the first real endpoint. Add one to get the hidden frame. The scorer checks the source prefix against the trace, including the closing endpoint after an even display count. A longer recording may follow. Use `verify` to independently regenerate the scores from the executable.

`abs_hold`, `abs_next` and `abs_blend` sum absolute RGB errors for the first image, the second image and their half blend rounded up. Divide by three times the image area to compare with `mae_before` and `mae_after`. The severe counts include each pixel once if any RGB channel is off by at least 64. Keep every pair, including repeated endpoints, uncertain motion and cuts.

The tracker samples 576 sites in 640 × 360 grayscale images. It checks tracking in both directions using only the endpoints. Motion is reported in pixels at width 1280 over the entire pair interval. Fewer than 144 reliable tracks or fewer than six covered regions yields `uncertain`. Coherence and speed describe apparent image motion. Neither controls the worker. See [examples with known references](../docs/progress/turns/README.md).

## Grid measurements

Add `--grid` to `verify` with either a compact or traced receipt. The flag works with the existing renderer. It needs no model or GPU. For an example, run the following after the two commands above.

```sh
python3 -B examples/clip_quality.py verify build/footage input.rgba build/test.json --gap 4 --frames 20 --grid
```

[Measured examples](../docs/progress/grid/README.md) · [Offline viewer](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/grid-66-replay/Neuron-Patches-66.html)

Each mode gets its own measurements. Coordinates start at the top left of the full image and frame numbers start at zero.

- `patch_t`, `patch_x` and `patch_y` locate the worst sampled 32 × 32 square. The search advances 16 pixels at a time and includes a final square flush with each far edge. Ties go to the earliest frame, then the first row and column. `patch_abs` is the sum of absolute RGB errors and `patch_mae` divides it by 3,072. This raw measure is independent of the optional model's `worst32` score.
- `grid_rms` has 32 entries. For each generated frame compute the signed error in (R + 2G + B) / 4. Measure the difference in that error between adjacent columns and between adjacent rows. Assign each difference to the later coordinate modulo 32, using x for horizontal differences and y for vertical ones. Each entry gives the root mean square over its own edges. Positions 0 and 16 line up with the two motion grids. Compare with neighboring positions and check the image for a scene edge.
- `temporal_rms` uses every consecutive pair of displayed images. Real frames have zero error. This score includes transitions into and out of them. A partial final interval stops at the last displayed image. The calculation uses fixed coordinates with no motion compensation.
- `grid0` through `grid31` and `temporal` are integer sums of squared jumps before dividing the brightness weights by four. To recover a mean square, divide by 16 times the relevant edge count. `grid_summary` performs this conversion and takes the square root.

## Compare adjacent runs

Record two comparisons with `--trace`. Each file includes the full CSV from `footage score` and a checksum covering it, the renderer, the input prefix and the window settings. Keep the same resolution, input, gap and displayed length. In this example the two comparisons share mode 65.

```sh
for mode in 65 66; do
    python3 -B examples/clip_quality.py record build/footage input.rgba "pair-$mode.json" --gap 4 --frames 21 --candidate "$mode" --trace
done
python3 -B examples/clip_chain.py pair-65.json pair-66.json
python3 -B examples/clip_quality.py verify build/footage input.rgba pair-66.json --gap 4 --frames 21 --candidate 66 --grid
```

To try the chain check with the included [Wheel receipts](../docs/progress/grid/README.md#replay-checks), run the following without a renderer or source clip.

```sh
python3 -B examples/clip_chain.py docs/progress/grid/wheel4-65-trace.json docs/progress/grid/wheel4-66-trace.json
python3 -B examples/test_clip_chain.py
```

[clip_chain.py](clip_chain.py) accepts two or more receipts in consecutive candidate order. It validates the full schedule, including any slots beyond a partial window, and compares every shared score and decision field except `changed`. That field counts differences from a different baseline in each comparison. Renderer hashes can differ between receipts. The input hash must match. This checks the saved reports. Use `verify` with the original renderer and source to regenerate images.

Output totals cover only displayed generated frames. `better` and `worse` count strictly lower and higher absolute RGB error. A tied total can hide changed pixels. `best` and `worst` give the most negative and most positive change in mean error, respectively. Add `phase` to the pair's starting `frame` to locate the displayed frame. `path_changes` counts changes to the first active flag in the order cut, sheets, stripes, scroll, translation, projected, guide, valid, then other. `cut_changes` counts changed cut decisions separately.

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
