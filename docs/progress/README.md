# When the camera rolls

[ZeroFG Neuron+](../../README.md) · **[Download the offline viewer](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/mode-62-gallery/Neuron-Compare.html)** · [Pair decisions](decisions.json) · [Measurements and hashes](measurements.json)

On the Khuul turn, mode 62 can put a cable back in place or replace part of a building with sky. The difference is how far the camera rotated between the two pictures it received.

These are desktop replays of actual OpenMW renders of *Morrowind*. The world was frozen while the camera moved. The reference is the real game frame set aside before running the estimator. Inspect the pictures here or save the HTML file and open it in a browser. Select a version, drag the divider or step through three moments in the same area.

Each triplet shows **192 × 96 pixels**. Lower numbers mean a smaller average absolute RGB error, in levels out of 255. Frames and pixel coordinates start at zero. The arrow in the caption connects the two frame numbers supplied to the estimator.

### The cable finds its place

**Khuul · cable** · Wheel · 720p ×2 · frame 9 · 8 → 10 · (264, 128)

At ×2 the line crosses a single roof silhouette. The older result repeats parts of the roof. The new frame still rounds off the fine branches against the sky.

Mode 61 | Mode 62 | Reference
:---:|:---:|:---:
<img width="288" src="wheel-61.png" alt="Khuul · cable, Mode 61"> | <img width="288" src="wheel-62.png" alt="Khuul · cable, Mode 62"> | <img width="288" src="wheel-truth.png" alt="Khuul · cable, Reference">
69.63 | 3.41 | target

### One bow in place of blocks

**Dagon Fel · bow** · Heel · 720p ×4 · frame 14 · 12 → 16 · (96, 228)

The bow breaks into rectangular patches in the earlier frame. The newer silhouette follows the curve. Look at the extra width and jagged edge along the left side.

Mode 61 | Mode 62 | Reference
:---:|:---:|:---:
<img width="288" src="heel-61.png" alt="Dagon Fel · bow, Mode 61"> | <img width="288" src="heel-62.png" alt="Dagon Fel · bow, Mode 62"> | <img width="288" src="heel-truth.png" alt="Dagon Fel · bow, Reference">
101.70 | 23.13 | target

### A wall through a turn

**Balmora · turn** · Dive · 720p ×4 · frame 6 · 4 → 8 · (4, 96)

A second roofline used to show through the wall. Mode 62 keeps the wall intact here, although it loses some texture at the join.

Mode 61 | Mode 62 | Reference
:---:|:---:|:---:
<img width="288" src="dive-61.png" alt="Balmora · turn, Mode 61"> | <img width="288" src="dive-62.png" alt="Balmora · turn, Mode 62"> | <img width="288" src="dive-truth.png" alt="Balmora · turn, Reference">
20.39 | 7.27 | target

### A boat in the wrong place

**Ebonheart · horizon** · Drum · 720p ×4 · frame 10 · 8 → 12 · (948, 260)

The held-out picture shows open sky here. The dark hull in the earlier result belongs elsewhere in the turn. Mode 62 clears it, with a softer horizon.

Mode 61 | Mode 62 | Reference
:---:|:---:|:---:
<img width="288" src="drum-61.png" alt="Ebonheart · horizon, Mode 61"> | <img width="288" src="drum-62.png" alt="Ebonheart · horizon, Mode 62"> | <img width="288" src="drum-truth.png" alt="Ebonheart · horizon, Reference">
131.79 | 0.40 | target

### Back to the earlier player

**Dagon Fel · rails** · Skiff · 720p ×4 · frame 10 · 8 → 12 · (4, 272)

Mode 46 was in the earlier gameplay comparison. The new result reconnects the horizontal beams near the edge. This spans several revisions, so the gain cannot be credited to 62 alone.

Mode 46 | Mode 62 | Reference
:---:|:---:|:---:
<img width="288" src="skiff-46.png" alt="Dagon Fel · rails, Mode 46"> | <img width="288" src="skiff-62.png" alt="Dagon Fel · rails, Mode 62"> | <img width="288" src="skiff-truth.png" alt="Dagon Fel · rails, Reference">
17.35 | 4.75 | target

### When the turn outruns the fit

**Khuul · longer gap** · Wheel · 720p ×4 · frame 6 · 4 → 8 · (484, 620)

The same route as the cable, now with four ticks between the supplied pictures. Both predictions miss. In this patch mode 62 puts sky where the real frame shows timber.

Mode 61 | Mode 62 | Reference
:---:|:---:|:---:
<img width="288" src="over-61.png" alt="Khuul · longer gap, Mode 61"> | <img width="288" src="over-62.png" alt="Khuul · longer gap, Mode 62"> | <img width="288" src="over-truth.png" alt="Khuul · longer gap, Reference">
30.00 | 119.70 | target

## Why the last example fails

At ×2 the game supplies frames 8 and 10. Neuron+ has to find frame 9. The camera has rolled about 24.5° between the inputs. Mode 62 found a camera fit for all 11 pairs.

At ×4 the same route covers about 49° between inputs. Now we ask for frames 5, 6 and 7 from frames 4 and 8. Look at the timber in the middle. It is hard to place from either side.

Khuul · input 4 | Withheld frame 6 | Input 8
:---:|:---:|:---:
<img src="over-input4.png" width="288" alt="Sky next to a roof"> | <img src="over-truth.png" width="288" alt="Timber in the center"> | <img src="over-input8.png" width="288" alt="The turn carries the timber out of view">

Neither mode accepted a camera projection on this pair. Mode 61 tried local motion. Mode 62 classified it as a scene change. **Every byte of the predicted middle frame matched input 4**, including the sky in the wrong place. The earlier version also missed, but its average error was lower.

The opposite happens on Drum. Here the camera rolled about 27.5° between frames 8 and 12.

Ebonheart · input 8 | Withheld frame 10 | Input 12
:---:|:---:|:---:
<img src="drum-input8.png" width="288" alt="The hull crosses the horizon"> | <img src="drum-truth.png" width="288" alt="The hull has moved past the crop"> | <img src="drum-input12.png" width="288" alt="The sky moves into view">

Mode 61 marked a cut and repeated input 8 exactly. Mode 62 validated a rotation and put the horizon back near the right location. These angles describe the test scenes. Lens, texture, contrast and occlusion all affect whether a fit succeeds.

## Across each route

Each row uses every generated frame over the entire 1280 × 720 image. The last two columns count pairs where the renderer used whole-frame projection or declared a cut. Both columns compare modes 61 → 62. All five routes are continuous.

| Route | Pairs | Mode 46 | Mode 61 | Mode 62 | Projected | False cuts |
|---|---:|---:|---:|---:|---:|---:|
| Wheel ×2 | 11 | 13.686 | 13.686 | 2.846 | 0 → 11 | 0 → 0 |
| Heel ×4 | 5 | 16.677 | 15.251 | 13.958 | 0 → 1 | 0 → 0 |
| Dive ×4 | 5 | 6.669 | 5.676 | 5.276 | 0 → 1 | 0 → 0 |
| Drum ×4 | 5 | 15.710 | 15.710 | 1.546 | 0 → 5 | 1 → 0 |
| Skiff ×4 | 5 | 1.940 | 0.942 | 0.942 | 5 → 5 | 0 → 0 |
| Wheel ×4 | 5 | 25.329 | 25.329 | 26.674 | 0 → 0 | 2 → 3 |

Skiff puts the earlier player in perspective. [ZeroSR shows the same rail](https://github.com/daniel-h-0/ZeroSR/blob/arena-v0.2.0/docs/progress/README.md#the-rail-straightens) in a different test. There it reconstructs more pixels at the same time. Here it is the missing instant that matters. Most of the improvement over mode 46 had already arrived by 61. For Heel and Dive the newer mode projected just **one extra pair** on each route. Those pairs supplied the dramatic close-ups.

## Which decision changed?

* **Camera.** The [rotation search](../../bench/resident/adaptive/bank.h) checks its proposed motion on patches outside the fit. A good result lets [projection](../../bench/resident/adaptive/project.h) sample the two real frames for each output time. Fixed graphics get a separate check.
* **Tile boundaries.** Different parts of a moving object can end up with conflicting predictions. Within eight pixels of a join, the [border check](../../bench/resident/adaptive/stagger.h) can borrow a neighboring prediction when its samples agree. The blocks on the bow show why local errors matter. That example also changes the camera fit, so it cannot isolate the border change.
* **Cuts.** The [scene check](../../bench/resident/adaptive/change.h) looks for surviving structure before declaring a new scene. Repeating an endpoint can avoid drawing a blend across an edit. A false cut leaves an object several frames behind.

See the [algorithm guide](../algorithm.md) for the other motion paths. [Prior Thor measurements](../../RESULTS.md) cover specific builds and drivers. The pictures here tell us about the host renderer. Device cost, timing and image quality still need their own measurements.

## How to reproduce the test

Each route supplies 24 top-down RGBA8 frames. At ×2 we provide 0, 2, …, 22 and score 11 intervening frames. At ×4 we provide 0, 4, …, 20 and score 15 intervening frames. We leave out trailing frames without a closing endpoint. We used [the mode 62 source](https://github.com/daniel-h-0/zerofg-neuron-plus/tree/f3f5e9c661698f411dcc7cc82e28d8d4a7f4f941) and GCC 13.3 on x86-64 Linux. From the repository root, use a fresh output path and a clip of your own.

```sh
mkdir -p build
g++ -O3 -std=c++17 -pthread -DRESIDENT_HEIGHT=720 examples/footage.cpp -o build/footage
build/footage score 1 1 4 61 62 < input.rgba > build/turns.csv
```

For ×2 replace the 4 with 2. Add the phase to the first input index to get the missing frame number. Divide `abs` by 2,764,800 for its RGB error. The `valid` column means the camera passed a check. Only `projected` tells you it drew the whole image.

For the pictures we fed [the renderer](../../examples/footage.cpp) only the endpoint stream using `generate 4 62` or `generate 2 62`. A second run with `score` reproduced the route errors. We searched 192 × 96 windows on a four-pixel grid inside a four-pixel margin for the largest decrease or increase in squared RGB error. The labels use absolute error. The viewer shows the chosen patch plus adjacent generated frames. At ×4 the three frames lie between the same endpoints. At ×2 they span three pairs.

Open [index.html](index.html) with its adjacent images or run `python3 docs/progress/pack.py Neuron-Compare.html` for a single file. For moving characters and real gameplay, use the [recording player](../../examples/gameplay.md#compare-modes-61-and-62).
