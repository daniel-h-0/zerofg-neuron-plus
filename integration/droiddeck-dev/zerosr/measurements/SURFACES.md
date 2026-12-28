# Where the grid and grain came from · 26 December 2026

See the [R3 measurements](PLACEMENT.md) for the later learned
placement filter on the same patches, the tests with true illumination
changes and the remaining cases where Full looks cleaner.

Zero Lab 13 Full looked cleaner in two Ace Combat 7 crops even though
[the next camera sample](CAMERA.md) favoured the new filter. The first
crop mixed single-frame and four-phase output. Matching history on both
sides still showed a regression. The private gallery (local captures only)
now calls the **New** version below **First**. **Revised** means revision 2,
commit `3cb21bc4`. All images here use laptop Vulkan. The NPU path
replays aligned output from the portable integer worker.

## The two reported views

Both are picture 5 of 8, draw 19, from 1280 × 720 to 1920 × 1080.
The 8× and 16× views use nearest-neighbour magnification. Measurements
use the original output pixels. Lower values in the table mean less
variation in the indicated band. These are quiet patches. Real texture
in the same band would also increase the numbers.

| View and measurement over eight draws | Lab 13 Full | New GPU | Revised GPU | New NPU | Revised NPU |
|---|---:|---:|---:|---:|---:|
| W1 canopy, grid with history | 0.503 | 1.402 | 0.085 | 1.402 | 0.084 |
| J P1 sky, fine variation with history | 0.691 | 1.116 | 0.605 | 1.160 | 0.610 |
| J P1 sky, change between draws with history | 1.082 | 2.018 | 1.090 | 2.052 | 1.093 |

The canopy grid on draw 19 alone was 0.045 in Full single, 0.546 in
Full with history, 1.441 in New NPU with history and 0.097 in Revised
NPU with history. Full single looks smooth here but its brightness
changes by 13.84 levels RMS between draws. Revised NPU with history
changes by 1.16. In the sky, single-frame fine variation went from
1.105 to 0.876 on NPU. Full single measured 1.004. These single-frame
comparisons ignore history while retaining the captured projection
offsets. The recording sweep below also has centred inputs.

The W1 measurement uses a 23 × 36 region starting at (947, 713).
The J P1 measurement uses 112 × 61 pixels from (1316, 370). Take
Y = (R + 2G + B) / 4 in 8-bit code values. Subtract the mean of the
four axial neighbours and measure RMS inside the crop. For the local
grid, group the residual by x and y modulo three after trimming to
whole periods. Measure the RMS of the nine means per frame across
the eight frames. [inspection](../temporal_bench/surface_tiles.py)
also returns the red-minus-blue residual, consecutive luma change,
and both luma metrics on draw 19.

## Matching the two screenshots

The Canopy and sky page (local captures only)
shows each complete viewing rectangle. The eight-picture readings below
cover the same marked boxes as before. The first NPU build and R8
consume byte-identical predictions. The large reduction in the grid
and grain comes from changing the display and history filter. The trial
weights account for a much smaller difference.

| 1.5× path | Canopy grid, single | Grid, jitter | Sky fine, single | Fine, jitter | Sky change, jitter |
|---|---:|---:|---:|---:|---:|
| Lab 13 Full | 0.093 | 0.503 | 1.004 | 0.691 | 1.082 |
| First GPU | 0.112 | 1.402 | 1.054 | 1.116 | 2.018 |
| First NPU | 0.117 | 1.402 | 1.105 | 1.160 | 2.052 |
| Full through R8 | 0.090 | 0.061 | 0.790 | 0.574 | 1.082 |
| R8 GPU | 0.104 | 0.062 | 0.858 | 0.592 | 1.104 |
| R8 NPU | 0.116 | 0.063 | 0.876 | 0.595 | 1.105 |
| Trial GPU | 0.096 | 0.062 | 0.851 | 0.590 | 1.101 |
| Trial NPU | 0.104 | 0.062 | 0.867 | 0.593 | 1.102 |

**Full still has a slightly smoother canopy in single-frame mode.**
On the reported draw the grid is 0.045 on Full single and 0.070 on
trial NPU with history. In motion the brightness changes by 13.839 on
Full single and 1.137 on trial NPU with history. On the sky, Full
with history still has slightly lower change. Neither clip supplies
a clean target. Use the [moving reference](PAN.md) to judge lost detail.

The original Full display uses 20% sharpening in both modes. All other
paths use 0% single and 20% jitter. The NPU outputs use the portable
integer worker and assume on-time replies. “Trial” on this page is a
laptop experiment with GPU `iu1g` and NPU `iv1n`. The
[replay record](evidence/temporal/focus-27.json) pins the executables,
the weight headers, inputs, camera labels, worker replies and full
output streams. To rebuild with private inputs and compiled chains,
run [focus_view.py](../temporal_bench/focus_view.py) with the original
gallery frames and the corresponding tree of 23-frame recordings.
It verifies the archived pixels, repeats each new replay and refuses
a change in camera order or output.

## Isolating the cause

Sample the 12 input pictures from draw 11 bilinearly at the projected
pixel centres of the crop. Over three cycles, phase means in time
order for the canopy were 168.3, 153.7, 161.2 and 145.4. The same
phase on consecutive cycles differed by only 0.79 levels RMS. The
place of the nearest input sample changes every three output pixels
at 1.5×. Giving its phase more weight turned the brightness offsets
into visible bands. In the sky, phase means were within 0.41 of one
another and two cycles differed by 2.01 levels RMS.

| Diagnostic on the original four-phase filter | Canopy grid | Sky fine variation |
|---|---:|---:|
| NPU, 20% display sharpening | 1.402 | 1.160 |
| Same route at 0% (`pick.0`) | 1.402 | 1.147 |
| Force the spatial correction to zero (`plain`) | 1.403 | 1.023 |
| Feed Lab 13 Full to the shared history filter (`jitter-same_gpu`) | 1.405 | 0.975 |
| Feed Lab 13 NPU to that filter (`jitter-same_npu`) | 1.405 | 1.050 |
| Set the placed four-sample blend to zero (`old`) | 0.386 | 1.181 |
| Zero the two learned adjustment vectors (`trust`) | 1.427 | 0.808 |

Revision 2 compares each placed observation to a bilinear sample at
the same projection. When phases disagree more than local structure
explains, it moves their weights towards equal shares. This adds
three reads in the settled branch. The balanced result is display
only. A separate contrast adjustment reduces the cubic boost and
the contribution from learned corrections in quiet areas. Single
frames reuse their existing samples. See [the spatial decoder](../spatial/README.md)
and [the history filter](../temporal_bench/TRAINING.md).

## Testing beyond those two crops

The 21 original bursts have three input sizes each. Use the same last
eight input pictures to select 12 × 12 output tiles for every method.
[The masks](../temporal_bench/surface_tiles.py) distinguish low texture,
a repeatable difference between camera phases, and very flat regions.
They can overlap. Here the grid measure projects the residual onto
the input sampling frequencies, including the diagonals, after removing
DC. It works at non-integer periods. Pool tile mean squares before
taking the square root. A tile observation includes all eight frames.

| Input | Quiet tiles | Fine variation, Full / New NPU / Revised NPU | Phase-sensitive tiles | Grid, same order | Change between draws, same order |
|---|---:|---:|---:|---:|---:|
| 1280 × 720 | 86,066 | 0.679 / 0.784 / 0.591 | 116 | 0.399 / 0.579 / 0.424 | 1.50 / 1.89 / 1.85 |
| 1136 × 639 | 87,918 | 0.619 / 0.714 / 0.548 | 210 | 0.320 / 0.562 / 0.366 | 1.48 / 1.79 / 1.76 |
| 960 × 540 | 87,031 | 0.552 / 0.573 / 0.446 | 435 | 0.211 / 0.558 / 0.281 | 1.64 / 1.85 / 1.84 |

Both revised routes reduce quiet-region energy at all three scales in
both modes. The phase-sensitive set is much smaller. There, Lab 13
Full retains an advantage on average. Motion contributes to changes
between draws. There is no high-resolution reference for these bursts.

## Checking the cost in real detail

The [chart](../temporal_bench/surface_chart.py) separates phase lighting,
added grain, weak lines and high-contrast lines. It includes genuinely
centred single frames and four projected phases at six ratios, four
with unequal horizontal and vertical scales. On NPU, temporal image
RMS on the weak lines went from 0.685 to 0.678, with gain dropping
from about 0.92 to 0.89. The single-frame gain on those lines dropped
from 0.911 to 0.860. Strong-line gain changed by less than 0.001.
Full retains some weak detail better. Quiet-region energy alone would
reward a blur.

On the 144 frozen 1080p render tests with history, averaging the two
revised routes equally, image RMS changed by −0.002%, phase variation
by −1.37% and fine-detail gain by −0.165 percentage points. Across
[96 moving renders](SOURCES.md), the NPU replay changed image RMS by
+0.112% and motion error by −0.033%. The soft town case at 1072 × 603
got **3.43% worse** on image error. Near-native recordings also
exposed excess softening.

| Revised vs Lab 13 on 96 [resampled recordings](RECORDINGS.md) | Image RMS | Motion RMS | Lower image / motion error |
|---|---:|---:|---:|
| GPU single vs Full | −1.35% | +0.66% | 69 / 43 |
| NPU single vs Full | −1.30% | +0.93% | 70 / 38 |
| NPU single vs Lab 13 NPU | −3.43% | −1.45% | 88 / 56 |
| GPU four phases vs Full | −6.69% | −3.10% | 95 / 49 |
| NPU four phases vs Full | −6.55% | −3.16% | 95 / 52 |
| NPU four phases vs Lab 13 NPU | −6.96% | −3.51% | 95 / 57 |

These are means of paired percentage changes at 1280 × 720, with
known phases and motion estimated on the reference. Lab 13 NPU uses
Grid Lite for this output. The original bursts above use the 1080p
specialists at the two exact ratios. Against each revised route's
own centred single frame, enabling history improved image error in
41 GPU and 42 NPU cases. It remains an option for suitable projections.

## Recompute

From the ZeroSR directory, run

```sh
python3 temporal_bench/surface_pairs.py measurements/evidence/temporal/surfaces-26.json
```

[The report](evidence/temporal/surfaces-26.json) stores paired results,
control hashes and the references to the existing camera, rendered and
video measurements. Each chart includes all 16 patches. Use `--surfaces`
with [camera_burst.py](../temporal_bench/camera_burst.py) when scoring
a prepared burst. For synthetic probes, run `surface_chart.py CHAIN`
with or without `--temporal`, adding `--worker WORKER` for the integer
reference or `--full` with the corresponding Lab 13 chain. The inputs
from the games stay private. No live hardware timing follows from
these quality results.
