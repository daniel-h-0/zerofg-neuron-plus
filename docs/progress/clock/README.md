# Camera acceleration in mode 69

[Download the offline viewer](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/mode-69-clock/Neuron-Clock-69.html) · [Per-frame scores, timestamps and hashes](measurements.json) · [Replay commands](../../../examples/clip_quality.md#camera-timing) · [Inline integration](../../../bench/resident/present/link/INLINE.md#optional-source-timestamps)

The input frames tell the estimator how far the camera moved. Their sampling times help distinguish a longer interval from a change in speed. When several successive estimates support acceleration, mode 69 moves both sampling positions along a curve. The viewer shows a bar for each input pair. Green marks a correction. The outlined bar identifies the selected pair.

## Orbit at frame 14

The renderer received frames 12 and 16. At the midpoint, the outer branches move closer to the withheld frame. The mean absolute RGB error over the full image fell from 6.3922 to 3.4032. The numbers over the images refer to this 192 × 96 crop at (0, 424).

Mode 68 · 23.9884 | Mode 69 · 11.2477 | Withheld frame
:---:|:---:|:---:
<img src="orbit-4-gain-68.png" width="300" alt="Orbit frame 14, mode 68"> | <img src="orbit-4-gain-69.png" width="300" alt="Orbit frame 14, timed mode 69"> | <img src="orbit-4-gain-ref.png" width="300" alt="Orbit frame 14, reference">

## Gale at frame 15

At three quarters of the way from frame 12 to 16 the full frame improved, but this region at (0, 24) got worse. The correction assumes the camera describes motion throughout the image.

Mode 68 · 3.9465 | Mode 69 · 4.3943 | Withheld frame
:---:|:---:|:---:
<img src="gale-4-loss-68.png" width="300" alt="Gale frame 15, mode 68"> | <img src="gale-4-loss-69.png" width="300" alt="Gale frame 15, timed mode 69"> | <img src="gale-4-loss-ref.png" width="300" alt="Gale frame 15, reference">

The viewer includes twelve examples selected for local gains or losses on an eight-pixel grid. Use **Split view** to compare a result with the reference, **Error ×3** for amplified differences from the reference and **Difference ×5** for the change between modes.

[Timing on recorded clips](../camera-study/README.md#mode-69-interval-accuracy) tests inaccurate intervals and includes a shake sequence where the correction increases error on 38 frames. These are separate tests from the OpenMW examples here.

## Desktop replay

We replayed 11 scripted 720p OpenMW sequences under three schedules. Each run starts at frame zero with empty history. The input hash covers 24 RGBA8 frames. The renderer saw only the selected endpoints and the interval between them. The other frames supplied the references.

* **×2** uses frames 0, 2, …, 22. Each pair has one midpoint.
* **×4** uses frames 0, 4, …, 20. Each pair has three intermediate frames.
* **Mixed** uses frames 0, 2, 6, 8, 12, 14, 18, 20 and 22. Each pair has one midpoint.

We assigned 10 ms per source step, giving intervals of 20 and 40 ms. This controls the ratio between consecutive intervals. It says nothing about game FPS or display pacing. The same scenes and some of the same withheld frames recur across schedules.

The table counts pairs that used acceleration and frames whose mean absolute RGB error decreased. Error uses all three channels over the entire frame on a 0–255 scale. The last column counts pixels with at least one channel off by 64 or more.

| Schedule | Corrected pairs | Improved frames | Mode 68 | Timed 69 | Large errors |
|---|---:|---:|---:|---:|---:|
| ×2 | 16 / 121 | 16 / 121 | 3.10108 | 2.82903 | 926,404 → 855,712 |
| ×4 | 9 / 55 | 27 / 165 | 7.66000 | 7.45930 | 4,444,269 → 4,320,283 |
| Mixed | 5 / 88 | 5 / 88 | 5.55747 | 5.41008 | 1,794,969 → 1,756,634 |
| All | 30 / 264 | 48 / 374 | 5.69034 | 5.47910 | 7,165,642 → 6,932,629 |

The other 326 frames were unchanged. None of the five cuts used the correction. Mode 69 without a clock matched mode 68 byte for byte across all 33 runs. On Orbit and Gust at ×4, reusing the previous real frame with zero elapsed time also reproduced the mode 68 output. The benefit here depends on timing and the particular camera paths. Abrupt changes in direction, stepped camera updates and foreground motion remain reasons to examine individual regions.

The [desktop scorer](../../../examples/clip_clock.py) reproduced all 33 runs using the 720p GCC 13.3.0 build of `examples/footage.cpp` in `mode-69-clock`. The measurement file records the binary digest and flags. [The source timing guide](../../algorithm.md#mode-69-source-timing) describes the activation checks.

## Hexagon v73 simulator

A separate test passed the same six RGBA endpoints to `Work::run` for five ×4 pairs at 40 ms per pair. The x86 host version of that test reproduced the timed desktop hashes above. The [simulator comparison](simulator.json) measures the 128-byte HVX build against that host output. The scores below describe differences between implementations. Each sequence contains 13,824,000 output pixels.

| Sequence | Identical frames | Changed pixels | Largest channel difference | Mean absolute RGB difference |
|---|---:|---:|---:|---:|
| Orbit | 14 / 15 | 97 | 6 | 0.00000960 |
| Gust | 14 / 15 | 35 | 1 | 0.00000116 |

The tests use a simulator and desktop executables. They do not measure handheld latency, power or display quality. The Android client, owner and worker also built for 720p and 1080p.

## Offline viewer

Run `python3 docs/progress/pack.py --clock Neuron-Clock-69.html` from the repository root. Use a new output filename. All 36 PNGs are included in the HTML.
