# Camera recovery, search cost and source timing

[Algorithm](../../algorithm.md#mode-67-camera-recovery) · [Recorded midpoint study](../midpoints/README.md) · [OpenMW rotations](../turns/README.md) · [Timing viewer](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/mode-69-clock/Neuron-Clock-69.html)

The change from mode 66 to 67 affected **six of 25,599 generated images** in the recording study. It mattered more on difficult scripted turns where the older search missed the camera motion. The mode 68 cycle counts below concern the camera search alone. Mode 69 changes how the renderer draws a turn when the source intervals are known.

Image comparisons use desktop scalar output against withheld frames. Mean absolute RGB error uses a 0–255 scale with equal weight per channel. A severe pixel has at least one channel off by 64 or more. Negative changes mean less error. Only the search test used the Hexagon simulator. There are no new device timings.

## Mode 67 on recorded gameplay

[All recording groups](67-replay.csv) · [Six changed images](67-changes.csv) · [OpenArena](67-arena.csv)

The two recording suites cover the same 371 windows as the [previous study](../midpoints/README.md). A 37-frame window supplies 18, 24 or 27 generated images at ×2, ×3 or ×4. The same windows recur across factors. The lab verified source and decoded-window hashes and matched the shared mode 66 scores.

| Size | Factor | Generated | Better | Worse | Change in severe pixels |
|---|---:|---:|---:|---:|---:|
| 720p | ×2 | 5,238 | 0 | 0 | 0 |
| 720p | ×3 | 6,984 | 2 | 0 | -2,333 |
| 720p | ×4 | 7,857 | 3 | 0 | -4,348 |
| 1080p | ×2 | 1,440 | 0 | 1 | -2,365 |
| 1080p | ×3 | 1,920 | 0 | 0 | 0 |
| 1080p | ×4 | 2,160 | 0 | 0 | 0 |

All six differences came from two windows. At 720p they came from recording 703 starting at frame 613. At 1080p the midpoint in recording 5 gained 0.0161 levels of mean error but lost 2,365 severe pixels. No cut decisions changed.

In the separate OpenArena test, four of 2,196 frames improved and the other scores tied. Severe pixels fell by 219,981 overall. The `blindhd` suite added two. Those 16 suites are separate from the [288 controlled pan midpoints](../midpoints/README.md#openarena-camera-pans).

### Controlled rotations

The [rotation test](../../../bench/resident/adaptive/stack/rolls.py) scores the camera estimate separately from the generated image. For each pair with a guide it measures the 95th percentile displacement error across visible sample sites in input pixels. The threshold column counts present guides above four pixels. Missing guides cannot pass. A pair can use a local estimate without a guide or reset.

| Test at 720p | Pairs | Guides 66 → 67 | Resets 66 → 67 | Above 4 px | RGB error 66 → 67 |
|---|---:|---:|---:|---:|---:|
| Grid | 528 | 513 → 527 | 11 → 1 | 24 → 0 | 3.7450 → 2.7857 |
| Random | 396 | 395 → 396 | 1 → 0 | 5 → 0 | 3.0820 → 2.9624 |

The [factor breakdown](67-turns.csv) includes 1,053 grid images and 792 randomized images. When both guides already passed, mean error fell by just 0.0388 on the grid and 0.0243 on randomized turns. These results concern frame generation. The [ZeroSR comparison](https://github.com/daniel-h-0/ZeroSR/blob/b5b8361159140ec5de92dd7efe02ed60da2991f2/tools/diagnostics/HISTORY.md#mode-69-and-camera-rolls) measures the effect of sharing motion on a different task.

## Mode 68 simulator cycles

The [camera search](../../../bench/resident/adaptive/view.h) can stop after checking two sample offsets when a fit stalls. The [v73 simulator study](68-time.csv) timed `View::find` after preparing the same state for each mode. Four workers ran two trials per mode in alternating orders, 67/68/68/67 or 68/67/67/68. The table sums both trials across the selected cases.

| Size | Cases | Cycles 67 | Cycles 68 | Reduction | Lower in mode 68 |
|---|---:|---:|---:|---:|---:|
| 720p | 9 | 21,341,041 | 19,396,622 | 9.11% | 3 / 9 |
| 1080p | 7 | 27,133,033 | 26,201,619 | 3.43% | 4 / 7 |

Only three of nine 720p cases got faster. Expensive failed fits account for much of the saving. The scalar and simulator reports agreed on validity, continuity, paired state, shape and valid fit parameters. The percentage applies only to this stage on these cases. It cannot predict frame rate.

## Mode 69 interval accuracy

[All schedules](69-intervals.csv) · [Sampling positions](../../algorithm.md#mode-69-source-timing) · [Inline timestamps](../../../bench/resident/present/link/INLINE.md#optional-source-timestamps)

Each resolution uses eight 37-frame windows from each of recordings 4–7. The test holds the fitted camera motion fixed and switches the correction on or off. The gap schedules repeat (2, 3, 4), (4, 3, 2), (2, 2, 4, 4, 2, 4), (2, 2, 2, 3, 3, 3) and (3, 4, 4, 4, 3, 2). At a gap of four the test scores three intermediate frames.

For each row, **3,776** generated frames enter the mean, including zero change when the correction is inactive. Equal assumes the same duration for every pair. Relative uses the known gap in frame indices. The noise tests alternate raising and lowering those durations. All are controlled schedules, without a measurement of when the game produced each frame.

| Size | Interval | Adjusted | Better / worse | Mean change | Change in severe pixels |
|---|---|---:|---:|---:|---:|
| 720p | Equal | 176 | 104 / 72 | -0.0041 | +278,323 |
| 720p | Relative | 879 | 878 / 1 | -0.4955 | -3,509,369 |
| 720p | ±1% | 638 | 634 / 4 | -0.3509 | -2,488,845 |
| 720p | ±6% | 48 | 38 / 10 | -0.0112 | -91,578 |
| 1080p | Equal | 176 | 104 / 72 | -0.0047 | +606,988 |
| 1080p | Relative | 890 | 885 / 5 | -0.5034 | -7,433,838 |
| 1080p | ±1% | 658 | 650 / 8 | -0.3525 | -5,302,365 |
| 1080p | ±6% | 58 | 50 / 8 | -0.0130 | -274,319 |

On the fixed-gap controls, equal and relative durations gave identical scores. On irregular input, treating unequal gaps as equal increased severe errors at both resolutions. If the host lacks real sampling times, keep ordinary submission. Completion times and presentation deadlines can suggest false acceleration.

### Camera shake

[Stress tests](69-shake.csv) use 72 scripted clips with eight pairs per clip and three samples per pair. The fractions are `1/d`, `floor(d/2)/d` and `(d−1)/d` for denominators 4, 5 and 7.

| Shake, 1,008 images | Better | Worse | Worst increase | Mean change |
|---|---:|---:|---:|---:|
| Half correction | 101 | 28 | +6.32 | −0.2330 |
| Current correction | 91 | 38 | +13.91 | −0.2547 |
| Shorter consistency history | 95 | 94 | +13.91 | −0.1380 |

Half strength reduced the worst error at the cost of a smaller average gain. Reversals, scrolling and the six actual cut pairs never triggered a correction. The cut sequences also contain turns on either side, which explains the nonzero activity in those rows.

## Builds and table conventions

The lab report at `f869111b054684d150bb3ca8314ddd502e95f5c5` identifies research revisions `dd3fa5e1` and `8da84a31` for camera recovery and controlled rotations, `0c4b9c72` for the stop condition and `bbe39f25` for source timing. The recorded mode 67 run predates the later parity optimization. The [offline viewer](../clock/README.md) uses its own scripted OpenMW inputs. A zero gap or factor in the CSV tables denotes the combined row. Do not sum it with its components. Recording IDs are local numerical indices. No game files are included.
