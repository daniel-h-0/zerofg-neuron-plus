# Midpoint error by pixel

[Download the offline viewer](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/midpoints-v1/Neuron-Midpoints.html) · [Full-frame CSV](pairs.csv) · [Build, hashes and crop scores](measurements.json) · [Use your own recording](../../../examples/clip_quality.md#midpoint-errors-by-pixel)

On Orbit frame 7, mode 65 lowers the mean RGB error from **2.5770 to 2.5746**. It fixes 396 severe pixels and introduces 428 elsewhere in the same frame. Frame 15 goes the other way. Error rises from 2.8079 to 2.8125 while severe pixels fall by 29.

Mode 64 | Mode 65 | Held-back frame 7
:--|:--|:--
![Orbit frame 7 in mode 64](orbit-07-before.png) | ![Orbit frame 7 in mode 65](orbit-07-after.png) | ![Orbit reference frame 7](orbit-07-ref.png)

Open **Orbit · 7** in a recent browser and choose **Change map**. Mint pixels got closer to the real frame and orange pixels got farther away. Tap **Largest loss** to inspect the branch against the sky at (376, 336). In this 96 × 96 square, error rises from 4.3208 to 4.5693. **Show error ×4** amplifies each channel's absolute error and clips it at 255. The scores always use the original colors.

## Full-frame results

Each row compares the same 121 hidden OpenMW frames at 1280 × 720. The middle columns count frames where the mean absolute RGB error fell or rose. Severe means at least one channel differs by 64 or more out of 255. A pixel counts as fixed when it leaves that group and as new when it enters.

| Modes | Frames with changed pixels | Lower error | Higher error | Mean before | Mean after | Severe fixed | New severe |
|---|---:|---:|---:|---:|---:|---:|---:|
| 64 → 65 | 27 | 25 | 2 | 3.1166525 | 3.1010721 | 18,825 | 10,985 |
| 65 → 66 | 1 | 1 | 0 | 3.1010721 | 3.1010715 | 1 | 4 |
| 66 → 67 | 7 | 3 | 4 | 3.1010715 | 3.1010824 | 20 | 28 |
| 67 → 68 | 0 | 0 | 0 | 3.1010824 | 3.1010824 | 0 | 0 |

Two Gale frames account for 4,513,514 of the 5,212,266 absolute RGB levels saved in total by mode 65. The effect is concentrated in a few turns. Only Retrace changed in mode 66. All seven changes in mode 67 came from Wheel. These short sequences tell us little about differences between modes 67 and 68 on other motion. See [additional camera tests](../camera-study/README.md).

Mode 64 | Mode 65 | Held-back frame 5
:--|:--|:--
![Gale frame 5 in mode 64](gale-05-before.png) | ![Gale frame 5 in mode 65](gale-05-after.png) | ![Gale reference frame 5](gale-05-ref.png)

## Viewer regions

The viewer includes six lossless 480 × 272 regions. Each shows both inputs, the true middle frame and both outputs. The table in the viewer covers the selected region. The three smaller images follow the same 96 × 96 square. Coordinates give its top left in the original frame. Drag the box, use the arrow keys to step eight pixels or hold Shift to step one pixel.

| Example | Why it is included | Severe fixed / new in region | Severe fixed / new in full frame |
|---|---|---:|---:|
| Orbit 7 | Slightly lower mean with more severe misses | 160 / 151 | 396 / 428 |
| Orbit 15 | Higher mean with fewer severe misses | 207 / 255 | 409 / 380 |
| Gale 5 | Largest drop in mean error | 4,875 / 1,583 | 9,640 / 4,495 |
| Retrace 11 | Only change between 65 and 66 | 0 / 2 | 1 / 4 |
| Wheel 1 | Largest increase between 66 and 67 | 2 / 5 | 6 / 11 |
| Heel 1 | Identical output with visible residual error | 0 / 0 | 0 / 0 |

For each changed frame, we searched origins at multiples of 32 and chose the region with the largest sum of absolute changes in per-pixel error. Heel uses a central region. The viewer searches within each region for the largest net gain, net loss and remaining error in 96 × 96 squares at eight-pixel intervals. A disabled button means no square passed that test. A square with a net gain can still contain pixels that got worse. Turn on the grid to check whether an edge lines up with a 32-pixel boundary.

## Renderer and reproduction

We used the Linux x86-64 scalar renderer from [1273157](https://github.com/daniel-h-0/zerofg-neuron-plus/tree/12731573daa0a1f5fa96e20625c1663b666bd701), built with Clang 18.1.3. SHA-256 of the executable was `84a73b311fa63cb3deb4e7a18814c04b77066ad8bcf58d4a140c10945800c233`. These measurements cover desktop image quality only. This release changes analysis tools and leaves the renderer unchanged.

Each of the 11 [OpenMW sequences](../clock/README.md) contains 24 frames. We used indices 0 through 22. Each pair of even indices supplies the inputs for one odd index. The synthesis process receives only those inputs. The scorer checks against the odd frame. Index 22 closes the last pair. Index 23 has no following endpoint. No timing history enters these comparisons.

The [manifest](measurements.json) records hashes for the 24-frame source and the 23-frame RGBA8 prefix used, full-frame RGB hashes for the six examples, PNG and decoded RGB hashes, and per-region measurements. The [484 rows](pairs.csv) cover every frame and comparison, including unchanged pairs. See the [column definitions](../../../examples/clip_quality.md#midpoint-errors-by-pixel) for the units. The individual crops have no preceding midpoint, so their temporal fields are empty.

To rebuild the viewer from this checkout, use Python 3.11 or newer with NumPy and Pillow. Run from the repository root with a new output filename.

```sh
python -B docs/progress/changes/pack.py Neuron-Midpoints.html
```

The [packer](../midpoint_viewer.py) verifies the CSV and images, recomputes every region score and jump location, then embeds the images in the page. Open it locally in a browser with `DecompressionStream` support. It makes no network requests. The [release](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/midpoints-v1) lists the SHA-256 of the distributed HTML. Compression library versions can change the HTML bytes while preserving decoded pixels.
