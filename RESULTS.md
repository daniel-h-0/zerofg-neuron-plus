# Neuron+ performance and image quality

[Overview](README.md) · [Mode guide](docs/algorithm.md#mode-guide) · [Reproduction guide](docs/validation.md)

On the AYN Thor, a competing GPU job ran faster in every matched comparison with Neuron+ modes 37 and 46. When frame generation ran alone, ReallyZero finished each pair faster at every tested setting. The contention tests measure how much GPU capacity remains available to another process.

The tables cover device measurements and separate host tests. Each section identifies the renderer, workload and metric it covers. They are separate experiments. The full recordings and run logs are outside this repository. The [desktop skyline example](examples/README.md#midpoint-error-map) is reproducible from this checkout.

## Mode 65 shared motion

The [rotation scorer](bench/resident/adaptive/stack/README.md#mode-65-rotation-results) covers 408 fixed and 144 changing pairs. It measures the motion that ZeroSR receives. On rolling case 2 the guide improved, but the reconstructed frame lost 0.044 dB on the software Vulkan replay. Compare the [OpenMW frame generation scores](docs/progress/README.md#mode-65-on-openmw) for Neuron+’s own interpolated output.

## Mode 70 at ×2

[Five interactive regions](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/mode-70-substep/Neuron-Substep-70.html) · [OpenMW and F1 results](docs/progress/substep/README.md)

At 720p on the desktop, the mode 70 midpoint had lower error than 69 on 367 of 384 targets in the F1 windows with regular changes every picture. It had higher error on 17. In the three-picture sections sampled at the original rate, 35 improved and 141 regressed. On 121 OpenMW targets, three got better, four got worse and 114 stayed identical. The 1,188 F1 outputs at ×4 matched. Both Hexagon v73 builds compiled. The [Thor times](integration/droiddeck-dev/zerosr/measurements/COST.md#neuron-by-size-multiplier-and-setting) came later: 7.1 ms for a 1080p pair in a slow pan and 12.0 ms in the fastest, against 6.4 to 6.5 and 10.1 with mode 69.

## Camera modes 67 to 69

[Recording and rotation comparisons](docs/progress/camera-study/README.md) · [Simulator cycles](docs/progress/camera-study/README.md#mode-68-simulator-cycles) · [Interval errors and camera shake](docs/progress/camera-study/README.md#mode-69-interval-accuracy)

Only six of 25,599 generated images changed between modes 66 and 67 on the recording set. Large gains concentrated on difficult scripted rotations. In mode 69, using the correct relative intervals reduced error on uneven schedules. Camera shake remained a failure case, with 38 frames worse under the current correction.

## Midpoint errors by pixel

[Offline viewer](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/midpoints-v1/Neuron-Midpoints.html) · [Per-frame results](docs/progress/changes/README.md)

On 121 desktop OpenMW midpoints at 720p, mode 65 reduced the mean RGB error from 3.1167 to 3.1011 compared with 64. It fixed 18,825 severe misses and introduced 10,985. Most of the gain came from two Gale frames. Mode 66 changed one frame, 67 changed seven and 68 matched 67 on all 121. The viewer includes a regression on Wheel and a pair with identical outputs on Heel.

## F1 recording at 120 fps

[Offline report](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/reference-v1/Neuron-F1.html) · [Method and scores](docs/progress/reference/README.md)

On desktop at 720p, mode 69 beat both endpoint copies and a crossfade on 382 of 384 driving midpoints where the picture changed regularly every frame. On windows with a three-picture rhythm, it beat all three on 0 of 264. Sampling every third picture there gave 75 wins in 88 comparisons with different endpoints and targets. This test used no source timing input.

## Recorded gameplay at ×2

[6,678 withheld frames and 288 controlled pans](docs/progress/midpoints/README.md) · [Eight motion experiments](docs/progress/midpoints/flow.md)

At 720p, mode 66 beat both holding the previous frame and averaging the two inputs on 2,302 of 3,004 modest-motion targets. Its gain over mode 65 averaged 0.0036 RGB levels. Of the 702 targets that failed to beat both controls, 401 closely resembled one endpoint. The lab used the withheld frame to identify that pattern.

Selective dense motion improved 108 of 133 pans using local synthesis. Error jumps at 32-pixel boundaries still increased. The experiment stayed in the lab.

## Square artifacts

Modes 44 and 45 differ in how they handle two equally exact predictions. The [desktop city](examples/README.md#tile-boundary-errors) illustrates a cost of spreading the vote. The 32-pixel grid weakens in the error map, but more pixels have a large error. A second scene with a stationary overlay shows a different outcome.

| Midpoint, mode 44 → 45 | Squared jump ratio at 32 px | At the 16 px offset | Raw mean squared jump | RGB MAE | Severe pixels |
| --- | ---: | ---: | ---: | ---: | ---: |
| City, 720p | 1.60 → 1.23 | 0.99 → 1.06 | 865 → 809 | 28.17 → 28.27 | 21.99 → 22.69% |
| City, 1080p | 1.59 → 1.26 | 1.01 → 1.06 | 814 → 773 | 29.54 → 29.66 | 23.58 → 24.21% |
| HUD, 720p | 2.23 → 1.17 | 0.97 → 1.10 | 218 → 191 | 5.18 → 5.04 | 4.51 → 3.69% |
| HUD, 1080p | 1.85 → 1.13 | 0.96 → 1.05 | 222 → 203 | 4.97 → 4.93 | 4.54 → 4.02% |

Each row uses a single synthetic triplet at all 32 translations on each axis. The simple temporal blend scored 1.00 at every position in each sweep. The city uses the scalar example. The separate HUD input is outside this repository. For that input the Thor replay matched the device scalar reference on all 256 scored outputs and the desktop runs agreed on the full-frame error sums. Scoring excludes the spacer pairs used for replay. The phase averages measure where discontinuities occur. Their visibility during play needs a separate check.

## Persistent screen details

Mode 46 tests for stable edges and corners before letting a pixel keep its screen position. Compare it to 45 with the [optional lab adapter](bench/resident/adaptive/lab/README.md). The lab at `42fc91b` retains the true midpoint and object classes. Each scalar profile gets only the two color inputs. The lab's frozen `rc3` profile runs on a desktop Vulkan implementation. Shipping GPU timings come from a separate test.

| Midpoint test | Overlay cases | Lab rc3 | Mode 45 | Mode 46 | Lower / equal / higher vs 45 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Controls, 720p | 15 | 7.08 | 9.06 | 5.13 | 13 / 2 / 0 |
| Controls, 1080p | 15 | 15.77 | 15.64 | 5.33 | 13 / 2 / 0 |
| Variations, 720p | 82 | 7.15 | 9.88 | 8.15 | 63 / 19 / 0 |
| Variations, 1080p | 82 | 22.76 | 19.75 | 12.05 | 59 / 23 / 0 |

Numbers are mean absolute RGB errors in levels out of 255. Each case with an overlay counts once. Controls contain 50 cases and variations contain 100 at each size. The variations repeat patterns at different speeds and positions. These are development cases, so the counts do not estimate how often gameplay will improve.

Whole-frame MAE increased in 24 of 300 case and resolution combinations, by at most 0.018. Thin-object MAE increased in 54 of 168 eligible combinations, by up to 0.066. A wire moving over a bright surface can look stationary for one pair. Check the image and the local masks as well as the average. One 720p overlay average still trails rc3.

On a separate 32-position sweep of a stationary overlay over a 20-pixel pan, the percentage of severe midpoint errors fell from 3.69% to 3.51% at 720p and from 4.02% to 3.07% at 1080p. On the procedural city the error slightly increased. All 256 mode 46 outputs including spacer pairs matched the scalar check on the device. The 128 measured outputs also agreed with the desktop renderer's absolute RGB error sums.

## GPU contention

### Mode 46 in the presenter

A driving excerpt at native 1080p and resized 720p supplied 60, 40 or 30 real frames per second. While the presenter targeted 120 Hz, a second process continuously ran 720p ReallyZero. In each comparison the foreground either used ReallyZero with the direct RGBA8 path or generated all requested images on Hexagon. The latter used four workers with a separate owner and acquisition in Post. The GPU still handled input, synchronization, Post and presentation.

| Target | Competing jobs/s, GPU → 46 | Paired gain | Range | Real age, GPU → 46 (ms) | Arrival gap p99, GPU → 46 (ms) |
| --- | ---: | ---: | ---: | ---: | ---: |
| 720p ×2 | 344.0 → 388.5 | 12.7% | 12.5–13.6% | 41.34 → 20.84 | 10.67 → 10.80 |
| 720p ×3 | 338.6 → 389.0 | 15.0% | 14.1–15.8% | 59.71 → 29.85 | 14.98 → 12.12 |
| 720p ×4 | 334.9 → 388.2 | 15.7% | 12.9–17.5% | 34.79 → 38.03 | 16.02 → 10.77 |
| 1080p ×2 | 301.8 → 382.0 | 26.4% | 25.2–27.6% | 44.59 → 24.58 | 14.14 → 10.89 |
| 1080p ×3 | 277.7 → 381.3 | 37.5% | 37.1–39.8% | 65.67 → 36.78 | 19.24 → 11.14 |
| 1080p ×4 | 260.3 → 380.8 | 46.4% | 45.1–48.0% | 53.24 → 46.15 | 24.85 → 11.02 |

The second job gained throughput in all 36 paired comparisons. Each row is the median of six runs per path, in both orders on DD-Turnip 1.2.0, 1.4.2 and 1.5.0. The middle six seconds of each nine-second trial supply the timing data. Compute changes within pairs before taking the median. At 720p ×4 the paired increase in real image age was **3.54 ms**. At every other setting all six paired changes favored mode 46.

The private Android reader received 14,040 of 14,040 real and 23,760 of 23,760 expected generated images with 46. The foreground GPU path delivered 13,976 real and 23,349 generated images. Every image arrived in order. Of 37,764 intervals with 46, 21 had nonincreasing requested presentation times, all within the first two seconds of their runs. The largest backward step was 2.41 ms. The control had one such step. During steady playback 29 of 25,884 arrival intervals with 46 were shorter than half a refresh, compared with 4,907 of 25,849 on the GPU path.

The workload measures spare GPU capacity and age at a reader. A game may see a different benefit. Power, physical presentation and end-to-end input latency need separate measurements. The older study below used a different source. Comparing its numbers directly with this table would conflate scene, integration and model changes.

### Earlier modes

A second process continuously ran 720p ReallyZero while the presenter played a driving clip at a 120 Hz target. There were six matched comparisons per row, 36 in total.

![Mode 37 raised throughput for the competing GPU job at all six settings. Real frames reached the reader earlier at five settings and later at 720p ×4.](docs/figures/load.svg)

The left panel shows throughput for the second process. Longer bars indicate more completed jobs per second. The right panel shows the age of the latest real frame at the [reader](#frame-delivery-at-the-reader). Points farther left indicate newer frames.

| Presenter | GPU generation | Neuron+ 29 | Neuron+ 37 | Paired gain with 37 | Range for 37 |
| --- | ---: | ---: | ---: | ---: | ---: |
| 720p ×2 | 361 | 405 | 407 | 12.9% | 12.6–13.2% |
| 720p ×3 | 356 | 408 | 407 | 14.3% | 11.1–14.6% |
| 720p ×4 | 351 | 409 | 408 | 16.2% | 15.9–16.7% |
| 1080p ×2 | 321 | 399 | 401 | 24.8% | 24.7–26.0% |
| 1080p ×3 | 297 | 400 | 401 | 34.9% | 34.1–35.9% |
| 1080p ×4 | 277 | 399 | 398 | 43.7% | 43.5–44.1% |

Each setting ran on DD-Turnip 1.2.0, 1.4.2 and 1.5.0 in both orders. Each nine-second run contributed its middle six seconds. The paired gain is the median of ratios for comparable runs, so dividing the displayed medians can give a slightly different answer. The clip played forward and backward at 60, 40 or 30 real inputs/s. The 1080p input was enlarged from the same recording. The Hexagon paths used a separate owner and [acquisition in Post](bench/resident/present/link/APP.md#polling-and-image-readiness).

### Frame delivery at the reader

A real frame's age spans publication of the source image to arrival at a private Android image reader. Arrival gap is the interval between successive delivered images. Values below summarize the runs' steady-state medians and 99th percentiles. Lower is better.

| Setting | Real age in ms, GPU / 29 / 37 | Arrival gap p99 in ms, GPU / 37 |
| --- | ---: | ---: |
| 720p ×2 | 40.28 / 25.42 / 19.70 | 10.26 / 10.31 |
| 720p ×3 | 59.85 / 27.65 / 29.32 | 12.39 / 11.73 |
| 720p ×4 | 33.50 / 35.55 / 37.46 | 15.40 / 10.34 |
| 1080p ×2 | 44.56 / 21.37 / 22.96 | 13.52 / 10.43 |
| 1080p ×3 | 66.77 / 30.58 / 34.89 | 18.24 / 10.46 |
| 1080p ×4 | 54.51 / 39.29 / 45.03 | 27.85 / 10.62 |

At **720p ×4**, mode 37 freed GPU capacity and narrowed the long gaps, but real frames arrived later. At **1080p ×4**, mode 29 had a lower median real age than 37 and left nearly identical throughput for the other job. Both are good reasons to keep mode 29 in comparisons.

Mode 37 delivered all 14,040 real inputs and 23,758 of 23,760 expected generated images after qualification. One 1080p ×4 run shortened two pairs. Mode 29 delivered all expected images. The GPU path delivered 13,995 real and 23,310 generated images. The first 15 inputs per run qualify without generation.

The private reader does not capture physical display timing. Actual game FPS, input latency, power and sustained thermal behavior still need game-session measurements.

## Cost of one warm pair

These are older modes on small motion. For mode 70, fast camera turns and ZeroSR beside it see [what each stage costs](integration/droiddeck-dev/zerosr/measurements/COST.md).

This separate, unpaced experiment measured staging the incoming real image, synchronization and generation of every requested phase into shared Vulkan images. These are median **milliseconds per source pair**. An ×4 result covers three synthetic images together. Presentation and a competing workload were absent.

| Setting | ReallyZero | Neuron+ 37 | Neuron+ 38 |
| --- | ---: | ---: | ---: |
| 720p ×2 | 2.176 | 3.346 | 3.438 |
| 720p ×3 | 3.256 | 4.680 | 4.706 |
| 720p ×4 | 4.510 | 5.765 | 5.780 |
| 1080p ×2 | 3.755 | 7.175 | 7.352 |
| 1080p ×3 | 6.884 | 10.226 | 10.528 |
| 1080p ×4 | 10.396 | 12.768 | 12.841 |

These trials used DD-Turnip 1.2.0 and four Hexagon workers. The 720p set comprised 14 game and four outdoor clips. At 1080p there were three native clips and one enlarged driving clip. A pair time alone cannot tell us whether every output met its presentation deadline.

## Quality against withheld images

The [gameplay player](examples/gameplay.md) compares generated frames with the corresponding withheld images. The mode 43 test uses five separate excerpts.

We held out real frames in 45 short clips from two game recordings and tested each at ×2, ×3 and ×4. Each case uses a 33-frame clip. The table averages the 135 cases equally, with 2,700 withheld images per algorithm. Smaller values are better.

| Metric | ReallyZero | Retained layers (37) | Filtered (38) |
| --- | ---: | ---: | ---: |
| Mean absolute RGB error on a 0–255 scale | 2.615 | 2.625 | 2.613 |
| Pixels off by ≥32 in at least one channel | 1.349% | 1.259% | 1.258% |
| Full 32×32 tiles with ≥256 such pixels | 1.605% | 1.401% | 1.400% |

Mode 38 had lower error than ReallyZero in 69 of 135 cases. ReallyZero had slightly lower average error at ×2 and mode 38 at ×3 and ×4.

| Factor | ReallyZero RGB error | Mode 38 RGB error |
| --- | ---: | ---: |
| ×2 | 2.153 | 2.181 |
| ×3 | 2.630 | 2.613 |
| ×4 | 3.061 | 3.046 |

### Thin lines and tile boundaries

* **Thin lines.** On a separate synthetic one-pixel rail test at ×3, switching from mode 37 to 38 raised mean error from 4.091 to 4.484 and the large-miss rate from 2.537% to 3.379%.
* **Grid boundaries.** Mode 38 had fewer dense tiles than the GPU but a stronger error change across the original grid and slightly larger frame-to-frame error changes. These metrics describe different defects. A tile can contain a sharp edge while staying well below 256 misses.
* **Source timing.** Compression and uneven timestamps limit the comparison. In six additional stretches of the recordings only 742 of 1,440 held-out images were within 3 ms of the ideal time. Those recordings also informed development. A broader test needs unseen, evenly timed inputs.

The game tables cover modes through 38. The [controlled overlay comparison](examples/README.md#midpoint-error-map) tests a local improvement, and its mode 43 run does not activate the global two-surface path.

## Motion through a background cut

In two synthetic replays on the Thor, mode 44 preserved the moving foreground through all six edits tested across ×2, ×3 and ×4. Mode 43 missed one. The table averages mean absolute RGB error over the six affected frames per scene, with each phase weighted equally. The reference is the actual withheld image.

| Foreground | Mode 43 | Mode 44 |
| --- | ---: | ---: |
| Moving slats, 720p | 33.60 | 14.06 |
| Moving brickwork, 1080p | 38.46 | 18.55 |

Two additional continuous-motion controls produced no new cuts. All 240 generated frames in these four mode 44 replays matched the scalar implementation. This narrow replay checks a specific failure. The [desktop demonstration](examples/README.md#motion-across-a-scene-cut) uses a separate scene and includes an example that still fails.

## Two moving colors over a third surface

[Mode 47](bench/resident/adaptive/coats.h) tries a specific case of foreground occlusion. It searches for two translating colors and estimates the motion behind both. In the held-back comparisons the mean RGB error fell in **42 of 54** clip and multiplier combinations. The other 12 tied.

| Held-back overlays | Mean error, 46 → 47 | Pixels off by ≥64 in any channel | Warm pair, ms | False cuts |
| --- | ---: | ---: | ---: | ---: |
| 12 clips at 720p | 16.66 → 6.96 | 14.15% → 4.71% | 4.35 → 5.05 | 138 → 35 |
| 6 clips at 1080p | 22.80 → 9.64 | 21.26% → 7.40% | 12.25 → 8.19 | 53 → 34 |

The graphics are synthetic, including the ones superimposed on gameplay. Each clip has 33 frames, with the intermediate frames withheld at ×2, ×3 and ×4. Clip and multiplier combinations carry equal weight. Times average the per-run warm medians on one AYN Thor with DD-Turnip 1.2.0 and four Hexagon workers. The 720p sample includes many pairs where mode 46 cheaply copied a source after misclassifying motion as an edit. The two resolutions use different scenes.

In a separate development sequence the new path detected two background cuts at all three multipliers and removed nine spurious cut decisions. A translucent control did not improve. One held-back clip with a third pattern still triggered 33 false cuts. The 3,360 generated images including both modes and the development set matched their respective scalar references. Those comparisons test implementation consistency, independently of the scores against the withheld frames.

## Repeated patterns

Repeated bars on a moving gate can match at offsets one stripe apart. Mode 48 checks the outer boundary to distinguish those offsets. The first implementation improved mean RGB error over mode 47 on 47 of 66 pattern and factor comparisons, with 19 ties. Another 30 comparisons on unrelated scenes tied. One full-screen grating had identical endpoints but a different midpoint. Both methods failed on it. Both also missed one background edit at all three multipliers at 720p.

The revised mode 48 skips the ordinary warp on tiles whose every pixel has a stripe result at every required time. The scores on all ten development clips were unchanged. Mode 49 then tested a different treatment of antialiasing. It estimates the fraction of each edge pixel covered by a bar. The improvement in average error came with a small increase in large errors.

| Development clips at ×4 | Warm ms per pair, 48 → optimized 48 → 49 | Mean RGB error, optimized 48 → 49 | Pixels off by ≥64 in any channel |
| --- | ---: | ---: | ---: |
| 5 at 720p | 8.38 → 7.72 → 7.97 | 8.75 → 8.38 | 5.498% → 5.510% |
| 5 at 1080p | 17.90 → 16.04 → 17.19 | 11.52 → 11.00 | 7.636% → 7.770% |

Across all 22 pattern clips at ×2, ×3 and ×4, mode 49 beat the optimized mode 48 on mean error in 47 cases and tied in 19. Large errors became more common in 37 cases. The 2,640 generated frames matched their respective scalar outputs. These are synthetic 33-frame lab streams. Intermediate frames are held back for grading. The two resolutions use different cases. Each timing averages per-clip warm medians on one AYN Thor with four workers and DD-Turnip 1.2.0. These times include the replay transfers and synchronization.

## Camera turns and scrolling

[Modes 50–52](docs/algorithm.md#camera-rotation-estimation) are optional. The largest changes came from camera turns where the edges move quickly. The estimator sees only the two source images. These are short diagnostic examples selected to show how the fit behaves.

| Sequence | Turnip | Scalar 48 | Hexagon 52 |
| --- | ---: | ---: | ---: |
| 166° perspective chart, 1080p ×4 | 9.92 | 42.18 | 86.20 |
| Xonotic Solarium, start, 720p ×2 | 91.58 | 86.46 | 92.18 |
| Xonotic Solarium, frame 816, 720p ×2 | 49.68 | 68.63 | 95.36 |
| Red Eclipse Institute, frame 300, 720p ×2 | 81.48 | 84.22 | 83.25 |
| SuperTux Frosted Fields, frame 720, 720p ×3 | 73.13 | 64.91 | 64.91 |

These are raw [CGVQM-5](https://github.com/IntelLabs/cgvqm) mean scores. Higher is better. Each comparison covers a single second with real frames interleaved at their original times, 16 spatial regions, no end padding and the same RGB reference. The [procedural chart](examples/README.md#camera-rotation-and-flat-scrolling) uses case 5 at 30 fps. [LOCI](https://huggingface.co/datasets/sum0214/LOCI-revisit-data/tree/9c3dbf3781d6e7acd92849b0db569be3b30213c0) supplied the 24 fps Solarium v3 03 and Institute v1 00 sequences. The [Frosted Fields recording by Dexxor](https://commons.wikimedia.org/wiki/File:SuperTux_Frosted_Fields_speedrun.webm) runs at 30 fps and was scaled to 720p with bicubic filtering. Indices are zero-based.

The outer columns compare untimed [paired sequence captures](docs/validation.md#capture-every-generated-image) on the same AYN Thor using Turnip 1.2.0. The middle column runs the earlier algorithm on the host. For the first Solarium pair sequence the **weakest region** scored 80.07 on Turnip and 75.61 on Hexagon. The mean alone misses that difference. The 166° chart is an extreme synthetic case. On that sequence the desktop and device implementations of 52 differed at 43 RGB positions out of 49,766,400 generated pixels, by at most three levels. Use [the sequence scorer](examples/README.md#sequence-scoring) to check your own gaps and regions.

For the scrolling check, modes 48 and 52 produced identical RGB in all 13,920 intermediate images across both SuperTux recordings ([second recording](https://commons.wikimedia.org/wiki/File:SuperTux_level_1_all_coins_run.webm)), ×2 through ×4 and both resolutions. These clips helped refine the scroll test. On [Guacamelee! by DrinkBox Studios](https://commons.wikimedia.org/wiki/File:Guacamelee!_STCE_B-roll_gameplay.webm), a separate check at 720p, one of 6,894 generated images changed. Mean absolute RGB error increased by 0.035 on that image. Matching an older version leaves its existing errors intact.

### Fast turns and flat scrolling

[Modes 53 and 54](docs/algorithm.md#scrolling-and-large-turns) address different failure cases. Mode 53 checks a whole-pixel displacement across the image. Mode 54 also looks for larger camera movement when the original fit leaves too much unexplained.

| Starting at Solarium frame 816 | Turnip | Scalar 52 | Hexagon 54 | Warm pair, 52 → 54 |
| --- | ---: | ---: | ---: | ---: |
| 720p ×2 | 49.68 | 95.36 | 95.36 | 3.56 → 3.60 ms |
| 720p ×3 | −13.97 | 28.82 | 89.26 | 6.63 → 5.63 ms |
| 720p ×4 | −59.81 | −17.56 | 85.26 | 8.04 → 6.78 ms |
| 1080p ×4 | −99.78 | −43.04 | 81.26 | 15.46 → 12.15 ms |

These are the same one-second, 16-region CGVQM-5 comparisons as above. The metric can give a negative score. In separate timing runs at ×4, mean absolute RGB error on the 24 generated images from 33 source frames fell from **17.43 to 4.46** at 720p and from **19.94 to 5.35** at 1080p. Warm medians include transfer and synchronization. At 1080p the 95th percentile with 54 was 16.33 ms. Turnip here is the ReallyZero renderer on the same driver version.

Across **7,348** intermediate images on two other 720p recordings, Xonotic Trident v1 00 and Red Eclipse Octavus v1 00 from the same archive, mean absolute RGB error fell from 5.345 to 4.346. The outer eighth on each side improved from 6.308 to 5.084. Of these images, 1,068 gained more than one level in mean error and three lost more than one. All three losses coincided with a sudden stop. These are other environments, with nearly the same recorded camera rotations as Solarium and Institute. The test changes appearance much more than motion.

Mode 54 matched 52 across all 43,233 generated images from both SuperTux runs, Guacamelee! and [FEZ by Polytron](https://commons.wikimedia.org/wiki/File:FEZ_trial_gameplay_HD.webm) at 720p, with SuperTux also tested at 1080p. The exact-color scrolling check did not fire on any of those recordings. On Frosted Fields at frame 720, ×4, Turnip scored 69.76 to 64.57 for both 52 and 54. On a separate synthetic pixel-art scroll with a changing label, 54 reduced 720p ×4 error from 9.34 to 0.71 at a cost of 1.00 ms per pair. Its effects on uncompressed pixel art and on compressed recordings deserve separate tests.

### Mode 55 on a side-scroller

An instrumented build of SuperTux 0.6.3 rendered consecutive RGBA8
frames and recorded its camera separately. Both modes saw only the two
real images. The application supplied neither the camera nor the
intervening frames to the estimator.

| Desktop scalar test | Generated images | Mode 54 | Mode 55 |
| --- | ---: | ---: | ---: |
| 13 development routes | 11,192 | 2.064 | 1.738 |
| 8 different levels held back during development | 5,840 | 2.502 | 2.224 |
| Same 8 levels after H.264 encoding | 5,840 | 2.303 | 2.190 |

Scores are mean absolute RGB error on a 0–255 scale, averaged per
generated image over ×2, ×3 and ×4. On the eight unseen levels, 402
native images improved by more than one level. None worsened by more
than one, though the largest increase was 0.915. The estimated shift
was within 1.5 pixels of the camera displacement on 851 of the 854
hinted images. That checks the main layer. Other layers can move at
different speeds. These routes are now known tests.

On the device, 42 paired windows from those game captures yielded 916
generated images per mode. Mean error fell from 4.767 to 3.612. The
direct RGBA8 ReallyZero control on DD-Turnip 1.2.0 scored 2.896. Two
level restarts accounted for about 62% of the residual gap. Keeping only ×2
across the eight windows tested at that rate, mode 55 scored 2.438,
mode 54 scored 3.281 and ReallyZero scored 2.858. Across all 42 cases
the median change in warm pair duration was **+0.235 ms**. This was a
quality improvement with extra work.

### Mode 56 on small moving objects

A local match can now survive when both layer votes miss the object.
This retest uses the same SuperTux routes as mode 55. All routes were
known during development. The desktop scalar renderer sees only the
two real frames. Each generated image has equal weight.

| Input | Images | RGB MAE 55 → 56 | Severe pixels 55 → 56 |
| --- | ---: | ---: | ---: |
| First 13 routes | 11,192 | 1.738 → 1.714 | 0.881% → 0.866% |
| Other 8 routes | 5,840 | 2.224 → 2.206 | 1.298% → 1.286% |
| First 13, H.264 | 11,192 | 1.854 → 1.840 | 0.595% → 0.587% |
| Other 8, H.264 | 5,840 | 2.190 → 2.178 | 0.743% → 0.735% |

The effect is easier to see in the affected tiles. A pixel counts as
severe when any RGB channel misses by at least 64 out of 255. Across
52,233 changed native tile images, 6,595 lost at least 100 severe
pixels and 10 gained that many. The largest improvement in a single
tile was 795 → 22, the largest regression 42 → 214. H.264 yielded
3,746 improvements and 6 regressions at the same threshold.

Grid boundaries remain visible in the error signal. On the 3,528
changed native frames the mean squared step in signed luma error fell
from 62.73 to 60.86 at 32-pixel boundaries. The average of the other
30 offsets excluding the half-tile dropped faster, from 53.56 to 50.11.
The grid ratio rose from 1.17 to 1.21. Local errors decreased, but the
grid pattern became more pronounced. Device cost remains unmeasured.

### Mode 57 on repeating scenery

We replayed two scrolling recordings at 720p and 1080p with ×2, ×3 and
×4 spacing. The renderer saw only each pair of endpoints. The results
below give every generated image equal weight. An image can contribute
to several tests. These are desktop development runs.

| Recording | Height | Images | RGB MAE 56 → 57 | Severe pixels 56 → 57 |
| --- | ---: | ---: | ---: | ---: |
| A | 720 | 3,273 | 6.889 → 6.238 | 3.281% → 2.549% |
| A | 1080 | 3,273 | 7.035 → 6.649 | 3.483% → 3.144% |
| B | 720 | 3,687 | 7.532 → 7.184 | 4.607% → 3.934% |
| B | 1080 | 3,687 | 7.164 → 7.110 | 4.049% → 3.951% |
| Both | Both | 13,920 | 7.166 → 6.816 | 3.883% → 3.427% |

Of the 4,454 outputs that changed, 1,422 improved by more than one RGB
level and 24 worsened that much. Cut decisions agreed throughout. The
largest regression was 9.62 → 14.06 at ×4 in recording B. The measured
successive steps were 0, 6, 6 and 14 pixels. A constant velocity between
endpoints predicts motion where the first recorded step stood still.
A second failure is choosing the wrong copy of a texture. This can move
a whole region by one period even where both endpoints match well.

Across 80 synthetic 2D controls, 141 of 4,800 outputs changed. Average
RGB MAE shifted from 4.7277 to 4.7263. The largest single increase was
0.1413. These controls and the recordings were available during tuning.
The handset cost and the appearance during live play remain unmeasured.

### Mode 58 on steep turns

The [turn example](examples/README.md#camera-rotation-and-flat-scrolling)
includes a 166° perspective sweep. The corners move much faster than the
center. A good fit lets the worker skip both local voting passes. A less
obvious cost is the extra sampling along the curved edges of the picture.

| Desktop test | Images | RGB MAE 57 → 58 | Edge MAE 57 → 58 |
| --- | ---: | ---: | ---: |
| All 18 example scenes at 720p | 1,080 | 1.359 → 1.272 | 1.522 → 1.375 |
| All 18 example scenes at 1080p | 1,080 | 1.088 → 1.055 | 1.153 → 1.107 |
| 166° sweep at 720p, all gaps | 60 | 2.854 → 1.662 | 3.046 → 0.928 |

The third row is part of the first. Each 33-frame sequence supplied 60
intermediate targets at ×2, ×3 and ×4 spacing. The edge column
measures the leftmost and rightmost eighths, together one quarter of the
image. In the full set, 16 targets improved by more than one RGB level.
The largest increase was 0.79. The flat controls include an independent
moving layer. Their rendered RGB values stayed identical.

A particularly helpful pair was frames 4 and 8 of `s1405`. With mode 57
the worker used local motion. Mode 58 projected the entire pair. Across
the three output images the error fell from 10.585 to 1.723. In one
v73 simulation with four workers and rolling buffers the total fell
from 18,684,825 to 7,480,148 modeled cycles. Each run matched its own
scalar reference. This example illustrates a change of rendering path.
On the same pair in the 151° sequence (`s1404`), both modes projected
the full image. The error improved from 1.552 to 1.217, while the extra
sampling raised the cost from 7,267,629 to 7,910,731 modeled cycles. The
simulator matched both scalar outputs. These are two individual trials.
Hardware time and the frequency of each path in play are still open.

To repeat both pairs, generate the 720p inputs in the turn example and
follow the [worker pool instructions](docs/validation.md#worker-pool-profiling)
with the following arguments.

```sh
RESIDENT_HEIGHT=720 SIM_WORKERS=4 SIM_LAYOUT=2 SIM_TIMING=1 \
    bash bench/resident/adaptive/profile.sh \
    "$HEXAGON_SDK_ROOT" build build/turns/s1405 4 4 57 58
RESIDENT_HEIGHT=720 SIM_WORKERS=4 SIM_LAYOUT=2 SIM_TIMING=1 \
    bash bench/resident/adaptive/profile.sh \
    "$HEXAGON_SDK_ROOT" build build/turns/s1404 4 4 58 57
```

### Caller-selected phases

A host with five display intervals between real images requested
ticks 1, 3 and 4. On eight paired windows at 720p and 1080p, mode 54
scored 6.35 against the 144 withheld images. The same estimator given
equal quarters instead scored 22.48. The set deliberately includes
exact scrolling, gameplay and camera turns. The size of this difference
depends on both the scene and the requested times.

The [inline client](bench/resident/present/link/INLINE.md) then ran
mode 55 on the device. Fourteen mapped-buffer tests produced 294
images. Twenty-four Vulkan tests with InlinePacer on DD-Turnip 1.2.0,
1.4.2 and 1.5.0 produced another 600. All 894 matched the scalar path
on this unit. The tests exercised missing outputs, reset, unusual
fractions and slot rotation. Old and mismatched workers were refused.
The Vulkan tests used synthetic issue times and blocking checks. They
establish correct handoff at the requested phases. They do not measure
the latency of a game or a physical display.

In another v73 check at 1080p (`s1425`, frames 4 and 8), the mode 58
output hashes differed from the host in the first and third phases.
The fitted coefficients agreed. Comparing all 6,220,800 generated pixel
positions found three RGB differences, none over one level, and no alpha
differences. Input and output range guards passed. A hash mismatch by
itself says little about the visible size of an error.

### Mode 59 on a falling object

A small object can cross two larger moving surfaces and lose both votes
for motion in its patch. [The falling object](examples/README.md#falling-foreground-object)
tests whether nearby overlapping estimates can recover the movement.
The renderer sees only the two inputs.

At the default origin the 32×32 patch at the midpoint had 929 → 342
incorrect pixels at 720p and 904 → 352 at 1080p. Counting only errors
of 64 or more in any RGB channel gives **780 → 44** and **707 → 8**.

To check alignment sensitivity, move the scene by every combination
of horizontal and vertical offsets from −16 to +15 pixels. Score the
same 80×80 area around the object, which moves with the scene. Each
row covers 1,024 offsets. Better and worse count offsets where the
number of severely wrong pixels fell or rose.

| Resolution | Phase | Better | Tied | Worse | Mean RGB error, 58 → 59 |
| --- | --- | ---: | ---: | ---: | ---: |
| 720p | ×2 midpoint | 976 | 48 | 0 | 24.16 → 15.92 |
| 720p | ×4 first quarter | 963 | 61 | 0 | 22.74 → 15.13 |
| 720p | ×4 midpoint | 976 | 48 | 0 | 24.16 → 15.92 |
| 720p | ×4 third quarter | 974 | 50 | 0 | 23.10 → 16.32 |
| 1080p | ×2 midpoint | 884 | 140 | 0 | 22.14 → 15.52 |
| 1080p | ×4 first quarter | 858 | 166 | 0 | 21.86 → 15.40 |
| 1080p | ×4 midpoint | 884 | 140 | 0 | 22.14 → 15.52 |
| 1080p | ×4 third quarter | 831 | 193 | 0 | 22.03 → 17.04 |

Individual pixels can get worse within an improved crop. The two
midpoint schedules agree on these statistics. They reuse the
same inputs and do not count as independent evidence. Severity misses
smaller errors. Across all four outputs per offset, mean RGB error in
the crop rose in 376 of 8,192 comparisons. Its largest increase was
2.14 levels.

On separate native game frames there were improvements and regressions.
One 1080p tile went from 722 severe errors to 70. Another went from
355 to 674 near an abrupt stop. A matching pattern on
both sides of the object can also support the wrong motion. The
example cannot predict how often these situations occur in a game.

The v73 worker and scalar checks agreed on the example at both
resolutions. On a separate 720p game pair at ×2 with four simulated
workers and rolling buffers, mode 59 reduced the severe count from
3,327 to 2,784, with 4,841,500 modeled cycles against 4,817,872.
An unchanged pair took 4,856,564 against 4,847,612. These are isolated
simulation results. Device cost and presentation timing remain open.

### Mode 60 on diagonal turns

The [diagonal camera example](examples/README.md#diagonal-turns-with-a-fixed-meter)
rotates through a textured scene. A checkerboard covers a fixed
320 × 80 rectangle in 42 of the 144 input pairs. Its opacity is 75%.
This is a development test. It deliberately stresses the geometry and
includes no independently moving objects.

The table compares mode 59 with mode 60. Errors are mean absolute RGB
differences on a 0–255 scale. The meter column covers only that
rectangle on images where it exists. False cuts count **pairs** once,
including when they were tested at multiple factors.

| Sweep | Images per mode | False cuts | Frame error | Meter error |
| --- | ---: | ---: | ---: | ---: |
| 720p, default | 288 | 36 → 0 | 11.831 → 1.510 | 31.05 → 8.48 |
| 1080p, default | 288 | 42 → 0 | 13.748 → 1.079 | 27.95 → 8.55 |
| 720p, all gaps | 864 | 36 → 0 | 12.145 → 1.538 | 31.29 → 8.59 |
| 1080p, all gaps | 864 | 42 → 0 | 13.853 → 1.099 | 28.48 → 8.68 |

The default run and the full sweep share inputs. The full sweep tests
every pair at ×2, ×3 and ×4. In 76 of its 1,728 comparisons frame
error increased, by less than 0.003 in each. The overlay map activated
on the 42 marked pairs and none of the others at both resolutions.
That only tests one kind of high-contrast graphic. The remaining
meter error includes background visible through the graphic.

**Failure case.** A weak diagonal estimate can obscure a
better single-axis fit. In a separate 168° Pannini test at 1080p,
the middle image of an ×4 pair went from 1.437 to 4.680 in an early
version. Rechecking weak near-horizontal cases against the ordinary
lens fit brought this image to 1.212. Across 32 separate lens and
scrolling scenes at 1080p, false-cut outputs fell from 54 to 11 out of
1,920. The largest increase in frame error was 0.245. Those scenes
also informed development. Mean RGB error across those images
fell from 3.600 to 2.955. Of the 1,920 images, 850 improved and
695 worsened. All 240 outputs from the four flat scrolling scenes
were unchanged. The larger gains came from a minority of hard turns.

The v73 functional simulator and scalar renderer agreed on the fitted
coefficients and all three outputs of the 168° pair in both modes.
Other turns can have small rounding differences. A separate test
compares early release of the first image against drawing the whole
set together. It caught a missing overlay map on later phases. Both
paths now use the same stored mask, including with uneven times.
These are offline results. Cost on a device, pacing and gameplay
quality still need separate tests.

### False camera match during a fast turn

In a 720p Xonotic recording the strongest center match was 184 pixels
right and 272 down. It belonged to a different part of the scene.
The original mode 60 discarded a much better nearby candidate.
Keeping both during the same search brought midpoint RGB error down
from 12.692 to 2.433. Mode 59 scored 2.430. The
[camera regression](bench/resident/adaptive/check_view.cpp)
plants a distant match in a procedural example, varies the order in
which jobs run and checks an interrupted retry.

We sampled four separate 13-frame windows from each of 40 recording
and resolution combinations. Each window supplies 23 generated
images across ×2, ×3 and ×4. The engine sees only the real endpoints.
The same 3,680 images were used for diagnosis and retesting.

| Version | Mean RGB error | Worst increase over 59 |
| --- | ---: | ---: |
| 59 | 5.63972 | — |
| 60 before the retry | 5.64746 | 10.262 |
| 60 with the retry and tighter projection checks | 5.62767 | 0.198 |

Against 59, 521 images improved, 185 worsened and 2,974 tied in
mean RGB error. The rare large change matters more here than the
mean. Four additional windows per case gave 3,680 disjoint images
from the same sources. Mean error fell from 5.932 to 5.922. Here
542 images improved, 243 worsened and 2,895 tied. The largest
increase was 0.820. These are development samples from 38 recordings.
Only two of the 40 cases used 1080p.

In a separate side-scrolling control, modes 59 and 60 returned the
same motion decisions for all 9,635 native pairs and for the same
pairs after a compression round trip. This scan stopped before
drawing. It supports the decision to keep simple scrolling separate
from the projection path.

The functional v73 simulation of the revised Xonotic pair matched
all eight scalar camera coefficients. The first and last quarter
images matched exactly. At the midpoint 24 pixels differed, with one
large error. The same projected coordinate rounded to adjacent
sixteenths of a pixel. At (940, 127) the largest difference between
the two sampled colors was 7 in the scalar renderer and 8 in the
worker. That crossed the threshold for preserving a stationary detail.
The worker kept a gray pixel where the reference was nearly black.
The peak difference between implementations was 46. Alpha, the
source checksums and the output guards all passed.

### Projection reuse across a row

In a pure pitch turn, each column at a given height shares a vertical
displacement. Its horizontal displacement is proportional to the
column coordinate. Reusing those terms inside one worker task reduced
the cycles for a synthetic 147° horizontal field of view, frames 4 to
8 at ×4. Each entry is a whole pair in millions of simulated v73
cycles, including the three generated images.

| Height | First in the run | Earlier projector | Shared row terms |
| --- | --- | ---: | ---: |
| 720 | Earlier | 11.632 | 9.493 |
| 720 | Shared | 11.630 | 9.485 |
| 1080 | Earlier | 25.891 | 21.260 |
| 1080 | Shared | 25.869 | 20.969 |

Both paths used the same mode 60 estimator, four workers and the same
binary within each run. The reverse 1080p run used a fresh build.
The three output hashes agreed between the two paths and with the host
in all four runs. A 151° yaw control at 720p took 9.635 to
9.432 million cycles in the first order and 9.597 to 9.452 million
in reverse. These measurements cover a small number of synthetic
camera moves. Device speed and display pacing remain open.

Reordering the arithmetic can change rounding. A separate host sweep
covered five sequences at ×2, ×3 and ×4, with 300 generated images at
each resolution. The two versions made the same camera and cut decisions.
RGB changed at 283 of 276,480,000 pixel positions at 720p and 5,172 of
622,080,000 at 1080p. Peak channel differences were 7 and 17 out of 255.
The largest mean absolute RGB difference on any image was 0.00628.
Alpha stayed identical.

### Mode 61 on large turns

Run the [large rotation sweep](examples/README.md#diagonal-turns-with-a-fixed-meter)
with `--stress`. This test generates a separate reference at each
output time. Both modes see only the endpoints. At each resolution
there are 180 continuous pairs, of which 45 have a fixed translucent
meter. The gap cycles through 2, 3 and 4 for 360 images per mode.
The field of view spans 28° to 107°. There are no moving objects.

| Height | Mode | Pairs mistaken for edits | Mean RGB error | Meter error |
| --- | ---: | ---: | ---: | ---: |
| 720 | 60 | 47 | 14.377 | 10.881 |
| 720 | 61 | 0 | 1.931 | 10.522 |
| 1080 | 60 | 70 | 20.065 | 11.230 |
| 1080 | 61 | 0 | 1.414 | 10.711 |

These are absolute errors on a 0–255 scale with GCC and floating-point
contraction disabled. The meter column covers its rectangle on the
90 images per height that contain it. Most of the gain comes from
recovering the camera turn. The meter itself remains difficult. Across
both heights, 687 images improved and 18 got slightly worse. The largest
increase in image mean error was 0.0029. A second build with Clang 18
gave 684 improvements and 21 regressions, with the same cut counts.

The separate integer search also checks the best remaining scroll proposal once
if a shorter, nearly equal one fails validation. A repeating map can
still be ambiguous. [The two-color test](bench/resident/adaptive/check_scroll.cpp)
forces 45 and 46 pixels to agree on the sampled strips. Only the
46-pixel move agrees with the rest of the image.

On a separate sweep with 60 lens and scrolling sequences per height,
both modes still misclassified four continuous pairs at 720p and nine
at 1080p as edits. Across 3,680 generated images from 40 recorded
sources the reported scores and decisions matched in both modes.
These comparisons used a separate host lab. The recordings are
outside this repository.

The desktop tests and the v73 simulator exercise specific inputs.
They do not establish frame pacing or visual quality on a handheld.

### Mode 62 on camera roll and layer boundaries

Run [the rotation example](examples/README.md#diagonal-turns-with-a-fixed-meter)
with `--bank`. Each height has 72 continuous pairs, with 144 withheld
images per mode and a translucent meter on 48 of them. The table gives
mean absolute error per RGB channel on a 0–255 scale. The meter column
includes the background visible through it. These are host measurements
with GCC and floating-point contraction disabled.

| Height | Mode | Pairs mistaken for edits | Mean RGB error | Meter error |
| --- | ---: | ---: | ---: | ---: |
| 720 | 61 | 28 | 23.401 | 14.754 |
| 720 | 62 | 15 | 16.805 | 12.701 |
| 1080 | 61 | 27 | 24.102 | 13.620 |
| 1080 | 62 | 12 | 20.040 | 12.625 |

The improvement depends on the lens. At 720p, between 34° and 119°
horizontal field of view, mean RGB error fell from 9.04 to 4.71.
On the same turns the meter error rose from 12.33 to 12.72. At 1080p
and 160° to 169°, mean error fell from 46.70 to 42.02 and meter error
rose from 13.47 to 13.62. At each height mode 62 still mistook nine of the 18
widest pairs for edits. The sphere has no independent foreground
motion or camera translation.

A separate host replay compared the predictions with withheld frames
from 21 side-scrolling routes. It includes 720p and 1080p at ×2 through
×4. A severe error means that at least one RGB channel differs by 64 or
more. Each image gets equal weight for the mean. The last column counts
pixel positions across all images.

| Sample | Images | Mode 61 | Mode 62 | Fewer severe errors |
| --- | ---: | ---: | ---: | ---: |
| Development | 1,139 | 1.6251 | 1.5408 | 1,056,964 |
| Other times on those routes | 1,134 | 1.5762 | 1.5497 | 377,439 |

On the second sample, 674 images improved and 131 got worse. The worst
increase in mean error was 0.154. To check for visible squares, measure
the jump in signed luma error between adjacent pixels. Divide its mean
square on the 32-pixel grid by its mean square away from both that grid
and the half-tile grid. That ratio fell from 1.188 to 1.142. A ratio
above one means tile edges still stand out on average.

On 3,680 withheld images from 40 recordings, mean error fell from
5.628 to 5.574. Of these, 2,224 improved and 639 got worse. Most
of the reduction in severe errors came from 20 images where the
scene decision changed. The worst regression was +4.15 in mean RGB
error on a fast turn. On the 3,660 images with the same scene
decision, mean error fell from 5.494 to 5.477.

For a separate check on missed edits, splice all ordered combinations
of 38 different 720p clips. Of 1,406 constructed cuts, mode 61 detected
975 and mode 62 detected 1,397. With the same overlay on both images
they detected 967 and 1,367. Both left all 304 continuous controls
alone. These artificial edits have a different distribution from cuts
in play.

Time jumps within the same recording are harder. On fixed motion fields
from mode 61, replacing only the scene decision detected 1,398 of
2,240 jumps compared with 1,323 before. It marked none of 2,560
continuous pairs as cuts, down from nine. This isolates the decision
rule. It does not run the new camera search, and a time jump between
similar views may look like continuous movement.

The recordings and replay harness are outside this repository. The
desktop checks exercise the estimator, the split output schedule and
the banded renderer. Mode 62 still needs hardware timing, a visual
review in games and a check of actual presentation intervals.

## Whole-pixel alternate motion

For a two-layer tile, the HVX renderer can tell once per run of rows
whether its second motion needs fractional taps. When both endpoints
land on whole pixels, two vector loads suffice. Each pixel still
chooses between the two trajectories, separately for each timestamp.
The [simulator check](bench/resident/adaptive/test.cpp) covers the
16 combinations of horizontal and vertical half steps on both layers
and adds thirds, quarters and a nonuniform schedule.

The table gives mean v73 simulator cycles in millions over two runs per
build. Both 720p pairs used mode 62, four workers and the sliding
window. The modified build ran second on Valley and first on Stars.

| SuperTux input | Drawing before | Drawing after | Whole pair before | Whole pair after |
| --- | ---: | ---: | ---: | ---: |
| Valley 260–263, ×3 | 4.012 | 3.918 | 8.625 | 8.546 |
| Stars 208–212, ×4 | 5.500 | 5.501 | 9.247 | 9.223 |

Valley spent 2.35% fewer cycles drawing. Stars was effectively flat.
The hashes of the motion and generated images matched the scalar
reference throughout. The profiling library's text grew by 6,240
bytes. Two pairs give a narrow view of the tradeoff. Hardware timing
and the frequency of integer alternate motion in play remain open.

## Mode 64 projection and fixed details

In the [16 OpenArena suites](docs/progress/mode-64-study.md), mean absolute RGB error fell from 5.686 to 5.570. There were 2,200,065 fewer severe pixels. Four images regressed. At horizontal fields of view of 155° and wider, the excess jump in squared luma error at the grid boundary fell from 40.24 to 24.74 levels squared. These scores use 2,196 withheld images. On the original 1,620 images alone the mean RGB error fell from 5.414 to 5.293.

[OpenMW](docs/progress/README.md#mode-64-on-openmw) improved on Wheel ×2 and Drum ×4. Dive ×4 had three gains and six losses. Three runs matched byte for byte. In [shared motion tests](bench/resident/adaptive/stack/README.md#rotation-tests), one of 408 records changed relative to mode 63. That change slightly reduced the final frame score on three ZeroSR profiles.

The comparisons use scalar host builds. Neither the [mode 63 simulator timing](bench/resident/adaptive/stack/README.md#mode-63-timing) nor the earlier Android benchmarks measure mode 64 throughput.

## Mode 63 on wide turns

[OpenArena and recorded gameplay](docs/progress/mode-63-study.md) cover 1,620 controlled images and 7,360 predictions from recordings. Mean RGB error fell from 5.7183 to 5.7157 on the recordings. In the widest fixed-origin views, [jumps in brightness error](docs/progress/mode-63-study.md#square-boundaries) increased every eight pixels even as whole-frame RGB error fell.

The [mode 63 gallery build](https://github.com/daniel-h-0/zerofg-neuron-plus/tree/mode-63-gallery) used GCC 13.3 on x86-64 Linux. These scalar checks compare modes 62 and 63 on the same 72 controlled rotations at 720p. They span fields of view from 34° to 169° and gaps of two, three and four. The scene stays continuous, so every declared cut is a mistake.

| Measurement | Mode 62 | Mode 63 |
|---|---:|---:|
| Pairs using projection | 49 / 72 | 69 / 72 |
| False cuts | 15 / 72 | 2 / 72 |
| Whole-frame RGB MAE, 144 outputs | 16.805 | 3.390 |
| 320 × 80 meter region MAE, 48 outputs with meter | 12.701 | 12.665 |

Of the 144 frames, 114 improved, 21 regressed and nine tied. The largest regression was 2.0241 to 2.0305 at seed 1122, phase 1. The largest improvement was 69.63 to 3.24 at seed 1168, phase 1. The meter changed much less than the full frame. The [OpenMW replays](docs/progress/README.md#mode-63-on-the-same-routes) show a smaller improvement on Dive and no change to Wheel ×4. The controlled rotations do not estimate average gameplay quality or hardware cost.

From the repository root, reproduce the [per-frame rows](docs/progress/wide-720.csv) with the [rotation test](bench/resident/adaptive/oblique.cpp). Divide `rgb_sum` by 2,764,800. For `meter=1`, divide `region_sum` by 76,800. Count `projected` and `cut` only on phase 1.

```sh
mkdir -p build
g++ -O3 -std=c++17 -pthread -DRESIDENT_HEIGHT=720 bench/resident/adaptive/oblique.cpp -o build/oblique
build/oblique --wide > build/wide-720.csv
```

## Integration tests

The [client lifecycle test](bench/resident/present/link/cycle.cpp) used a single borrowed device on DD-Turnip 1.5.0. It held an output through a 23-second pause, drained the 720p session, switched to 1080p, deliberately broke the next connection and recovered in a new 720p session. The pinned images survived and the broken session produced no finished image.

Two six-second ×4 presenter replays with packed 10-bit sources, integrated Post and the optional startup and depth changes each delivered 180 real and 495 generated images. All 1,998,000 sampled RGB positions agreed with the replay reference across the two runs. This checks delivery and identity. A matching reference can still have motion errors.

For a new result, include the [comparison details](docs/validation.md#reporting-results) and identify the actual question being tested. A throughput gain, a shorter queue and a better image each need their own evidence.

## Mode 65 desktop replay

At 720p the mode 65 scalar worker reduced Heel ×4 mean absolute RGB error from 13.95170 to 13.52826. Dive ×4 moved from 4.31783 to 4.31465 with three regressions. Four other runs matched mode 64 exactly. The [comparison on the same withheld frame](docs/progress/README.md#mode-65-on-openmw) shows why a full-frame score can obscure regional errors.

These runs use the 720p [gallery build](https://github.com/daniel-h-0/zerofg-neuron-plus/tree/mode-65-gallery) and no device or simulator. Mode 65 device latency, frame pacing and power remain open.
