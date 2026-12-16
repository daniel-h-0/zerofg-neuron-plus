# Desktop frame generation tests

[Overview](../README.md) · [Pair source](pair.cpp) · [Mode guide](../docs/algorithm.md#mode-guide) · [Device testing](../docs/validation.md) · [Gameplay demos](gameplay.md)

[Mode 70 at ×2](clip_quality.md#comparing-modes-69-and-70) compares the updated local sampling filter with mode 69. [Inspect five OpenMW examples](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/mode-70-substep/Neuron-Substep-70.html) or [review the full scores](../docs/progress/substep/README.md).

[Midpoint comparisons](clip_quality.md#midpoint-errors-by-pixel) count the pixels each mode fixed and the ones it made worse. Use the [offline viewer](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/midpoints-v1/Neuron-Midpoints.html) to examine the same spot in both outputs and the withheld frame. [OpenMW measurements](../docs/progress/changes/README.md) cover the full frames.

[Recording cadence and hidden frames](clip_quality.md#measuring-a-recording) covers source checks, ×2 and ×4 scoring, and [results from a 120 fps F1 recording](../docs/progress/reference/README.md).

The desktop example runs the scalar C++ renderer on a 48-pixel skyline pan behind a stationary overlay. Only the endpoints enter the estimator. The built-in scene requires no game recording.

[Mode 69 timing](clip_quality.md#camera-timing) compares a timed replay with mode 68 and with mode 69 receiving no timestamps. The [offline viewer](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/mode-69-clock/Neuron-Clock-69.html) marks the pairs that used the correction. It includes both fixed and varying intervals.

[Short clip verification](clip_quality.md) checks the frame order, real endpoints and per-frame scores of two adjacent modes. The [OpenMW results](clip_quality.md#openmw-windows) cover six 20-frame windows.

[Grid measurements](clip_quality.md#grid-measurements) locate the worst sampled 32 × 32 region and measure changes in brightness error over space and time. [Compare adjacent runs](clip_quality.md#compare-adjacent-runs) checks whether the shared mode produced the same scores in both. Try the [offline patch viewer](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/grid-66-replay/Neuron-Patches-66.html) without a recording.

[Midpoint measurements](clip_quality.md#midpoint-baselines) compare ×2 output with holding the first image, using the next one and blending the two. The [camera viewer](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/mode-68-gallery/Neuron-Turns-68.html) includes cases where a simple blend wins in a local region.

## Build and run

From the repository root on Linux or WSL, use a C++17 compiler.

```sh
mkdir -p build
g++ -std=c++17 -O2 examples/pair.cpp -o build/pair
build/pair 38 4 build/filtered
build/pair 40 4 build/strokes
build/pair 43 4 build/surfaces
```

Open each output directory’s `index.html` locally. Each row shows the generated frame, the true intermediate view and absolute per-channel error amplified four times. Click a picture to inspect the native resolution. Each run needs a **new** directory with an existing parent.

The console prints the resolution, mode, multiplier and two flags, followed by the mean absolute error (MAE) for each generated phase. `cut=1` means the colors come from the nearest endpoint. See [motion through an edit](#motion-across-a-scene-cut) for the moving mask case. `separated=1` means the two-surface model was accepted. Mode 43 introduced that test and later modes can still report `separated=0`.

## Midpoint error map

Black indicates agreement with the reference. Bright pixels mark differences along the ring, the building edges and the ticks below. Rectangular errors can result from a shared motion estimate. Their shape alone cannot identify a hardware fault.

![Large misses in 32 by 32 tiles around the overlay, comparing modes 38 and 40. Six tiles have different counts.](../docs/skyline.svg)

In the sixth row, large errors in the [crosshair tile](../docs/figures/pixels.svg) fall from 120 to 18. Its upper-left pixel is `(608, 352)`. The [motion map](../docs/figures/field.svg) shows the initial displacement at column 19, row 11, using zero-based coordinates.

To inspect that choice in [`pair.cpp`](pair.cpp), stop just after `work.run()` in mode 38 and read `state->fine[11][19]`. This tile picked `(-48, 0)`, the background motion. The map groups the `(x, y)` components of each entry into `(-48, 0)`, `(0, 0)` and everything else. Later votes and pixel checks can change which source samples reach the output.

These numbers come from the built-in **720p ×4** example. The three MAE columns cover the entire image. Both count columns refer to the midpoint. A large miss is a pixel whose absolute error reaches 32 in at least one RGB channel.

| Mode | ¼ MAE | ½ MAE | ¾ MAE | Large misses in frame | In overlay region |
| --- | ---: | ---: | ---: | ---: | ---: |
| 29 | 0.903804 | 0.981280 | 0.599182 | 7,851 | 2,138 |
| 37 | 0.875060 | 0.955119 | 0.580812 | 7,831 | 2,076 |
| 38 | 0.875041 | 0.955119 | 0.580804 | 7,831 | 2,076 |
| 39 | 0.868694 | 0.950731 | 0.579972 | 7,728 | 1,973 |
| 40 | 0.866989 | 0.948181 | 0.576266 | 7,674 | 1,919 |
| 41–44 | 0.867000 | 0.948167 | 0.576269 | 7,674 | 1,919 |

The crosshair tile already improves in **mode 39**. Mode 40 saves 54 more large misses across the region compared with 39. Modes 41 through 44 have identical metrics here. Mode 43 reports `separated=0`, so this scene cannot establish whether its two-surface fit helps. [`check_sheets.cpp`](../bench/resident/adaptive/check_sheets.cpp) includes positive and negative cases for that branch.

### Tile counts

1. Compare `frame-2.bmp` with `reference-2.bmp` in the same output directory. Use the two unscaled images. The displayed `error-2.bmp` multiplies each difference by four and clips it at 255.
2. For MAE, sum the absolute channel differences and divide by `1280 × 720 × 3`. For a large miss, count the pixel once if its largest absolute channel difference is at least 32.
3. Starting at the top left with zero-based coordinates, take `480 ≤ x < 800` and `192 ≤ y < 544`. Split this region into ten columns and eleven rows of 32×32 pixels. The rectangle includes background visible through and around the overlay.
4. Sum the misses in each tile. The tile beginning at `(608, 352)` has 120 misses in mode 38 and 18 in mode 40. The white outlines mark all six tiles whose counts changed.

To print the two grids with Python 3, run this after the builds above. The [example writer](pair.cpp) uses a 54-byte header followed by top-down BGR rows with no padding at 720p. This snippet assumes exactly that layout.

```sh
python3 - <<'PY'
from pathlib import Path

for name in ("filtered", "strokes"):
    folder = Path("build") / name
    a, b = [(folder / (stem + "-2.bmp")).read_bytes()[54:]
            for stem in ("frame", "reference")]
    assert len(a) == len(b) == 1280 * 720 * 3
    grid = [[0] * 10 for _ in range(11)]
    for y in range(192, 544):
        for x in range(480, 800):
            i = 3 * (1280*y + x)
            if max(abs(a[i+c] - b[i+c]) for c in range(3)) >= 32:
                grid[(y-192)//32][(x-480)//32] += 1
    print(name, sum(map(sum, grid)), "large misses")
    for row in grid:
        print(" ".join(f"{value:3}" for value in row))
PY
```

No full tile reaches the [dense-tile threshold](../RESULTS.md) of 256 misses on this midpoint. That metric alone would hide the change. The skyline is one controlled example. Its ordering of modes need not carry over to game footage.

## Motion across a scene cut

A perforated screen moves 12 pixels right and 12 down. The background changes at 60% of the interval. The renderer receives only the two endpoints. Open the three local pages to see the error maps.

```sh
build/pair 43 4 build/hold --cut
build/pair 44 4 build/move --cut
build/pair 44 4 build/strong --strong-cut
```

On the 720p midpoint the first two runs both report `cut=1 separated=1`. Mode 43 freezes the entire first image. Mode 44 moves the screen and holds the background, reducing the mean absolute RGB error from **51.82 to 9.70**. Inspect the apertures, where previously covered pixels have to be filled from the same input.

The last run increases the color change behind the screen. Both modes report `cut=1 separated=0` and repeat the nearest endpoint. Midpoint error stays at **48.15**. This example demonstrates a limit of the detector. Both scenes are synthetic.

## Falling foreground object

```sh
build/pair 58 2 build/layers --crossing
build/pair 59 2 build/crossing --crossing
```

Two textured surfaces scroll left by 24 and 12 pixels while a square drops by 48 pixels. Both runs use the same input pair. Only the scorer sees the true midpoint. The outline below each output marks a 32 × 32 region where both background motions can outvote the square.

The `tile` line counts pixels with any RGB mismatch and the subset off by at least 64 in one or more channels. The `phase` line averages RGB error over the **whole** image. Local damage to a small object can be hard to see in a global average. This example puts the object deliberately across a patch boundary. See the [measured results](../RESULTS.md#mode-59-on-a-falling-object) for the limits of this test.

### Grid origin sweep

```sh
g++ -std=c++17 -O3 bench/resident/adaptive/crossing.cpp -o build/check-crossing
build/check-crossing --quick
build/check-crossing > build/crossing-720.csv
```

Add `-DRESIDENT_HEIGHT=1080` for the larger image. The quick check uses four placements. The full test moves the complete scene through all 1,024 grid origins with no frame dumps. Each placement produces a midpoint at ×2 and three outputs at ×4. The two midpoint rows use identical source times and different output schedules.

The first two columns give the origin in scene coordinates. The `severe` counts and RGB MAE follow an 80 × 80 crop centered on the square’s halfway position. The last five columns cover the whole frame. They count severe errors removed and introduced, all changed RGB pixels, the largest net increase on one tile (zero if none), and the number of tiles with a net increase.

## Custom frame pairs

```sh
build/pair 38 3 build/my-pair earlier.rgba later.rgba
```

* Supply a mode from 24 through the [current maximum](../bench/resident/adaptive/modes.h), a factor from 2 through 4 and a new output directory.
* Each input is exactly one opaque, tightly packed, top-down RGBA8 frame without headers or row padding. The default size is 1280×720 (3,686,400 bytes per input). For 1920×1080 (8,294,400 bytes), compile with `-DRESIDENT_HEIGHT=1080`.
* The viewer writes `a.bmp`, `b.bmp` and `frame-1.bmp` through `frame-(factor-1).bmp` in time order. RGB previews omit alpha. With two supplied inputs there is no known intermediate image, so no score or heatmap is shown.
* For a quality comparison, keep an evenly timed sequence. For example, at ×3 pass frames 0 and 3 as inputs and independently compare the generated frames to held-out frames 1 and 2. Note any uneven timestamps.

Run `bash examples/check.sh` to check the demo and raw-input handling. The example initializes a new pair each time. It cannot measure streaming history, Hexagon speed or Vulkan synchronization.

## Tile boundary errors

The [phase tool](phase.cpp) measures whether errors stay aligned with the renderer’s 32-pixel grid as the image shifts. The built-in scene has distant lights, nearer windows and a railing scrolling behind a fixed window frame. It requires no external assets.

```sh
mkdir -p build
g++ -std=c++17 -O3 examples/phase.cpp -o build/phase
build/phase --city 0 44 45 46 > build/city.csv
build/phase earlier.rgba later.rgba midpoint.rgba 0 44 45 46 > build/own.csv
```

Use the same RGBA8 format and height option as for the pair example. The last input is the true midpoint. Only the first two frames go to the estimator. Mode 0 here is the rounded midpoint blend. Real modes begin at 24.

The tool writes its summary to stderr. Each input moves right by 0–31 pixels, then down by 0–31 pixels in a separate sweep. A 64-pixel inset follows the content, so every grid position sees the same material. The zero shift occurs once in each sweep. Each run starts with fresh motion estimates.

* **Phase 0** covers jumps into columns or rows 32, 64, 96 and so on. **Phase 16** covers the offset grid. A ratio of 2 means the average squared jump in signed brightness error is twice as large there as at all other positions combined. The temporal blend on the city reads 1.000×. With no off-phase jump energy the ratio is undefined.
* **Mean squared jump** averages across all positions. A lower ratio alone might only mean greater error elsewhere.
* Check **MAE** and **severe** (any color channel off by 64 or more) as well. The [city results](../RESULTS.md#square-artifacts) show why.

The CSV contains one row per mode, direction, input offset and grid position. Sum `squared` or `absolute` and divide by the matching sum of `n` before comparing positions. The remaining metrics repeat for each position of a given image. `full_rgb_sum` is the full-frame sum of absolute channel errors, including the border. `spk` is the mean squared difference of the signed luma error from its four-neighbor average, divided by mean squared luma error, with 0 for a perfect image. The luma weights are 0.2126, 0.7152 and 0.0722 on the stored RGB levels.

## Camera rotation and flat scrolling

The [rotation generator](rotate.cpp) puts the same procedural texture on a sphere or on a flat plane. A perspective turn stretches the view near the left and right edges. A flat scroll moves each row by a fixed shift. The estimator only receives two RGBA8 buffers. Use the camera settings to label tests, never to guide the fit.

```sh
mkdir -p build/turns
g++ -std=c++17 -O3 examples/rotate.cpp -o build/rotate
g++ -std=c++17 -O3 examples/phase.cpp -o build/phase
build/rotate 720 build/turns 5 16
for clip in 1405 1416; do
    for i in 0 1 2; do
        dd if="build/turns/s$clip" of="build/turns/$clip-$i.rgba" bs=3686400 skip=$((15+i)) count=1 status=none
    done
    build/phase "build/turns/$clip-0.rgba" "build/turns/$clip-2.rgba" "build/turns/$clip-1.rgba" 0 48 > "build/turns/$clip.csv"
done
build/rotate --verify 720 build/turns 5 16
```

Each file holds 33 consecutive frames. Allow 117 MiB per 720p clip or 262 MiB per 1080p clip. The generator declines to replace a clip. Use `--verify` to compare every byte against a fresh rendering. For 1080p, use file numbers starting at 1420, `bs=8294400`, and a matching 1080p phase executable.

| Case | Motion | Horizontal field of view in degrees |
| --- | --- | --- |
| 0–5 | Perspective yaw | 28, 68, 93, 124, 151, 166 |
| 6–8 | Equidistant fisheye yaw | 120, 160, 180 |
| 9 | Cylindrical yaw | 135 |
| 10–11 | Panini yaw, distance 1 | 126, 165 |
| 12–13 | Perspective pitch | 112, 150 |
| 14–15 | Perspective or Panini yaw with a moving lattice and fixed meter | 114, 144 |
| 16–17 | Constant scroll or three scrolling layers with lattice and meter | Flat |

Case 16 advances by nine texels per frame. Case 17 samples at three different rates of 7, 14 and 21 texels per frame in the opposite direction. The angular rates also vary across cases. Compare algorithms on the same clip. The table does not isolate the effect of FOV alone.

## Diagonal turns with a fixed meter

The [procedural test](../bench/resident/adaptive/oblique.cpp) rotates the camera across a textured surface. Some pairs have a semi-transparent checkerboard fixed to the display. The worker sees only the two endpoint frames. Each reference is rendered directly at the requested intermediate time.

From the repository root, run the following in a fresh output directory.

```sh
mkdir -p build
for h in 720 1080
do
    g++ -std=c++17 -O3 -ffp-contract=off -DRESIDENT_HEIGHT="$h" \
        bench/resident/adaptive/oblique.cpp -o "build/oblique$h"
    "build/oblique$h" > "build/turn$h.csv"
done
```

Use `--quick` for four pairs. The full sweep has 144 pairs and 288 generated frames per mode at each height. It covers eight horizontal fields of view from 36° through 164°, six screen directions and three turn amounts. The `mrad` column gives the requested half-angle in milliradians. The renderer reduces it for long focal lengths. The gap cycles through 2, 3 and 4. Each direction always uses the same gap in the default sweep. Pass `--all-gaps` to render every direction at every factor, giving 864 frames per mode and height.

To compare modes 60 and 61 on larger rotations, run the same binaries with `--stress`. This independent sweep uses 180 pairs per height, a fixed overlay on every fourth pair and 360 output frames per mode. The focal-length and angle convention above still applies. The other invocations continue to compare modes 59 and 60.

```sh
for h in 720 1080
do
    "build/oblique$h" --stress > "build/large$h.csv"
done
```

See [large turns](../RESULTS.md#mode-61-on-large-turns) for scores and limitations.

For a camera that turns and rolls together, pass `--bank` to those same
binaries. It compares modes 61 and 62. For example, run

```sh
for h in 720 1080
do
    "build/oblique$h" --bank > "build/bank$h.csv"
done
```

Each run generates 72 real pairs and 144 withheld images per mode at
×2, ×3 and ×4. The horizontal field of view ranges from 34° to 169°.
A fixed translucent meter covers part of 24 pairs. The renderer rotates
each screen ray in 3D and samples a textured sphere. It generates the
withheld image at each requested time independently of the estimator.
The two extra columns are `axis_z`, the component of the unit rotation
axis along the viewing direction, and `twist`, which marks a fitted
three-axis rotation. The first is dimensionless. Compare [the measured scores](../RESULTS.md#mode-62-on-camera-roll-and-layer-boundaries).

`rgb_sum` is the sum of absolute RGB errors. Divide by three times the number of pixels in the frame for mean error on the 0–255 scale. On rows with `meter=1`, divide `region_sum` by `3 * 320 * 80` for the rectangle alone. It includes the background seen through the meter. Compare the `cut` and `projected` flags before interpreting a change in error. A cut on this continuous scene is always a false alarm. `mask` indicates that the worker used its screen-space overlay map.

See [the results and limitations](../RESULTS.md#mode-60-on-diagonal-turns). The turns are a development test. Flat scrolling, camera translation and moving objects need their own controls.

## Sequence scoring

With the example clips above, use [footage.cpp](footage.cpp) to compare the camera experiments against mode 48.

```sh
g++ -std=c++17 -O3 -ffp-contract=off -pthread examples/footage.cpp -o build/footage
for clip in 1405 1416; do
    build/footage score 4 1 234 48 50 51 52 53 54 < "build/turns/s$clip" > "build/turns/score-$clip.csv"
done
```

The GCC command above reproduces the existing desktop comparison settings. For a closer reference to the Android and Hexagon camera fits on an x86-64 host with FMA support, we also tested the following Linux build at each height.

```sh
for h in 720 1080; do
    clang++-18 -std=c++17 -O3 -march=native -DNDEBUG -ffp-contract=on -pthread \
        -DRESIDENT_HEIGHT="$h" examples/footage.cpp -o "build/ref$h"
done
```

Clang 18.1.3 with expression-level contraction matched the saved device results for all 1,400 generated images in 67 sequences at modes 52 and 54. Disabling contraction on the same compiler reproduced differences in four sensitive test cases. `-ffp-contract=fast` also differed in three. This is a diagnostic for those builds and clips. An adjacent rounding choice can change a discrete motion decision. Always record the compiler and flags when comparing outputs across platforms.

Supply consecutive RGBA8 frames on standard input. The default size is 1280×720. For 1920×1080 compile with `-DRESIDENT_HEIGHT=1080`. Use the right build for your data. Raw files carry no dimensions or frame rate. Modes start at 43.

* `score 4 1 234` runs four host workers, takes every pair at each of ×2, ×3 and ×4, and uses the intermediate frames only for scoring. A hop of 3 in place of 1 takes every third pair within each factor. The first mode is the baseline. Each mode produces 60 rows for a 33-frame clip with all three factors and hop 1.
* `scan 4 1 1234 54` inspects the estimator on these gaps plus adjacent real frames. It skips synthesis. Phase 0, cut −1 and zero error counts mark unscored rows.
* `generate 4 54` accepts **only** the spaced real frames on standard input and emits the three generated RGBA8 frames per pair in time order. For a full-reference video metric, interleave them with the exact input frames and align with the hidden originals. End the sequence at the last complete pair.

In the score CSV, `frame` is the zero-based index of the first endpoint. The target is `frame + phase`. Divide `abs` by three times the number of pixels for RGB MAE. The `edge` sum covers the outer eighth on either side and `center` covers the central quarter. Divide each by a quarter of the full denominator. `large` counts pixels with at least one RGB error of 64 or more. `changed` counts RGB pixels differing from the first mode, independent of ground truth.

Check `valid` for a fit passing validation, `guide` for its use in early refinement and `projected` for whole-image synthesis. Shape codes 0, 1, 2 and 3 identify general, perspective, Panini and equidistant fits. Parameters can be present for rejected fits. Treat a valid shape as a motion hypothesis.

The `coats` column records an accepted fit of two flat colors over a third moving surface. For mode 53 or later, check `scroll`, `scroll_x` and `scroll_y` for a separately validated whole-pixel translation. These displacements span the entire source pair. In the `s1416` example, a gap of four should report (−36, 0) with no camera fit and zero RGB error. [The example check](check.sh) verifies this on all three gaps. [The camera test](../bench/resident/adaptive/check_view.cpp) also renders a faster diagonal turn in both directions and compares the middle image to a separately rendered view.

Mode 55 adds `translation` at the end of the score rows. It identifies a verified suggestion on inexact scrolling scenes. `valid` includes it. Read `tx` and `ty` for its full displacement and `guide` to see whether it guided refinement. The exact `scroll` path stays independent. A proposal never sets `projected` for the entire frame, though a tile can use it after local comparison.

To compare the local check, pass `55 56` as the two modes to `footage score`. The `changed` column counts RGB pixels different from the first mode. Changes are confined to uncut pairs with both `translation` and `guide`. A value of one in both columns makes a pair eligible. Its predictions may still be identical.

For the repeat check, pass `56 57` and compare `tx` with `translation` and `guide` in both rows. A new or changed shift is possible in mode 57. The two columns alone cannot tell you whether a repeating layer determined the outcome. Both modes use the same cuts and exact-scroll path.

Pass `57 58` for the [steep turn check](../docs/algorithm.md#steep-turns-and-narrow-lenses). Compare the edges as well as the center. A successful fit can turn a false cut into interpolated motion. A change is also possible when both modes project the frame, because the sampling density can differ. Check fast scrolling with two different speeds, an overlay and a moving object as controls.
