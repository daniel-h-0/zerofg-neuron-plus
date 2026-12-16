# Midpoint error in recorded gameplay

[Results](../../../RESULTS.md) · [Per recording](recordings.csv) · [Motion groups](groups.csv) · [Cadence](cadence.csv) · [OpenArena](pans.csv) · [Flow experiments](flow.md)

Mode 66 beat both holding the previous frame and blending the two inputs on **2,302 of 3,004** modest-motion 720p midpoints. The difference from mode 65 was much smaller. Mean absolute RGB error fell from 4.1705 to 4.1670 levels out of 255. Counting improved frames alone exaggerates that change.

## Recorded frames

The desktop test covers 6,678 withheld frames from 371 windows of 37 frames each. The 720p set contains 38 recordings. Ten recordings also ran at 1080p. These populations differ, so the rows cannot establish which resolution works better. Adjacent frames from one recording are correlated.

Every other frame is a real input. The intervening image stays with the scorer. **Hold** repeats the earlier input, **Next** copies the later one and **Blend** averages the two, rounding halves up. **Beat both** counts mode 66 errors strictly lower than both Hold and Blend on the same image. Next is included for context. Each image has equal weight and lower error is better.

| Group | Images | Hold | Next | Blend | Mode 65 | Mode 66 | Beat both |
|---|---:|---:|---:|---:|---:|---:|---:|
| 720p all | 5,238 | 8.9320 | 8.9066 | 7.4002 | 4.2616 | 4.2585 | 3,992 |
| 720p modest | 3,004 | 7.6518 | 7.4815 | 6.1792 | 4.1705 | 4.1670 | 2,302 |
| 720p modest pan | 368 | 5.7636 | 5.7933 | 4.7266 | 3.4198 | 3.4189 | 227 |
| 1080p all | 1,440 | 12.8039 | 12.7581 | 10.6294 | 3.4668 | 3.4649 | 1,423 |
| 1080p modest | 419 | 9.2766 | 9.2508 | 7.3751 | 3.1188 | 3.1165 | 412 |
| 1080p modest pan | 58 | 10.7941 | 10.5408 | 8.9730 | 5.2068 | 5.2064 | 53 |

The [motion classifier](../../../examples/clip_midpoints.py) tracks the two endpoints. With fewer than 144 valid tracks or fewer than six sufficiently covered regions, the speed is uncertain. **Modest** means 0.5 through 16 pixels of median displacement at a normalized width of 1280. **Pan** requires at least 60% of tracks to agree with the median vector within the larger of one pixel and 35% of the median speed. A moving object can satisfy that test.

Within modest 720p motion, 2,170 frames improved from mode 65 to 66, 277 worsened and 557 tied. Severe pixel positions fell from 22,022,260 to 22,016,559. A severe pixel has at least one RGB channel off by 64 or more. [The OpenMW examples](../seams/README.md) show how a local regression can coexist with a better frame average.

## Cadence and nearby inputs

Of the 702 modest 720p frames that failed to beat both controls, **401** closely resembled an endpoint. We classified a target as close if its error to one endpoint was less than a tenth of the error to the other. Only one of these 3,004 targets repeated an endpoint exactly.

| Withheld target | Images | Beat both | Failed to beat both |
|---|---:|---:|---:|
| Close to an endpoint | 404 | 3 | 401 |
| Remaining frames | 2,600 | 2,299 | 301 |

The distinction depends on seeing the withheld image. A real-time renderer cannot use it to choose a frame. A separate tracking check found 401 of the 404 close targets moved less than 0.25 pixels on the nearer side and more than 0.5 pixels on the other. The two counts of 401 measure different things.

The shorter interval was at least 90% of the longer one in each close triple. File timestamps can look regular even when game motion advances unevenly. Encoding, repeated updates and the recording process could all contribute. For [mode 69](../clock/README.md), use source sampling times when available. These mode 66 results do not measure the effect of turning that option on.

### Changing the sample interval

The table uses 30 of the same 720p recordings. A step of one selects frames 0, 1, 2 and then 2, 3, 4. A step of two selects 0, 2, 4 or 1, 3, 5 according to the offset. Each triple fits within the original window. Tux Racer is recording 12 in that set.

| Set | Step | Offset | Images | Near endpoint | Beat both | Blend | Mode 66 |
|---|---:|---:|---:|---:|---:|---:|---:|
| Matched | 1 | 0 | 4,086 | 509 | 2,844 | 6.427 | 4.598 |
| Matched | 2 | 0 | 2,043 | 30 | 1,698 | 9.109 | 6.605 |
| Matched | 2 | 1 | 1,816 | 20 | 1,533 | 9.058 | 6.587 |
| Tux Racer | 1 | 0 | 144 | 123 | 0 | 3.415 | 3.797 |
| Tux Racer | 2 | 0 | 72 | 0 | 72 | 4.493 | 2.472 |
| Tux Racer | 2 | 1 | 64 | 0 | 63 | 4.551 | 2.589 |

The Tux Racer result changes sharply with spacing. Across all 30 files, errors increased at wider spacing even as the fraction beating both controls rose. Wider steps change both endpoints and targets. These measurements cannot justify dropping real frames during play.

[Cadence rows](cadence.csv) labelled `full` cover all 38 recordings at step one. `matched` covers recording indices 8–13, 700–711 and 740–751. Individual rows cover that matched set. A blank pause field means tracking for that half interval was unavailable. The lab cross-checked all 2,043 step-two, offset-zero errors against the ×4 midpoint results.

## OpenArena camera pans

The lab rendered 72 independent midpoint tests per row. Six horizontal fields of view from 45° to 155° crossed six speeds from 0.75 to 15 normalized pixels and two directions, horizontal and diagonal with roll. Motion was calibrated on 880 rays. The source frames were 32 ms apart. Within each resolution the HUD toggle kept the same camera paths, with game animation still active. The 1080p replay used another part of the demo with 4× MSAA.

| Input | Mode 65 | Mode 66 | Improved | Worse | Mode 66 cuts |
|---|---:|---:|---:|---:|---:|
| 720p | 1.7173 | 1.7159 | 33 | 5 | 0 |
| 720p HUD | 1.9615 | 1.9587 | 58 | 4 | 0 |
| 1080p | 2.3607 | 2.3591 | 27 | 3 | 1 |
| 1080p HUD | 2.3997 | 2.3975 | 46 | 0 | 0 |

[Per-speed rows](pans.csv) include mode 69. Its reported errors and severe counts matched mode 66 in these independent triples. A single pair cannot exercise the acceleration history. The large error during a 10-pixel foreground crossing remains included.

## Build and data

These are Linux scalar quality measurements from lab revision `4dddaa5d59fed147c7c1c04931e7cef3657a21e8`. The lab used Clang 18, C++17, `-O3 -ffp-contract=on -march=native -pthread`, FFmpeg and OpenCV 5.0.0. [Recording rows](recordings.csv) give source and renderer SHA-256 values. `total` covers the recording at that height, while `images` and the score columns cover its modest subset. The pan table identifies input and score hashes for each suite. No raw recordings, game data or device timings are included.

[Run the midpoint scorer](../../../examples/clip_quality.md#midpoint-baselines) with your own tightly packed RGBA8 sequence and `--candidate 66` to compare modes 65 and 66. Use `--gap 2 --frames 37 --trace`. The standalone tool shares the endpoint classifier and baseline calculations. Reproducing the tables exactly requires the lab recordings and window selection.
