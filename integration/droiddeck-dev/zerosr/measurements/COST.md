# What each stage costs

How long ZeroSR and the two frame generators take on the AYN Thor (Snapdragon 8 Gen 2: Adreno 740, Hexagon v73), on the NPU and on
the GPU, and which settings change that. Times are per source frame for ZeroSR and per pair of source frames for frame generation.
Every table names its date and conditions. Figures from different tables were taken with different builds and clocks, so compare
within a table first. [What is still to be measured](#still-to-be-measured) is listed at the end.

## Who does what

| Part | A neural network? | Runs on | Chosen with |
|---|---|---|---|
| ZeroSR's spatial network (ZeroSR15 for 1.5×, ZeroSR20 for 2×, Grid Lite for any size) | Yes, small convolutional ones | NPU (HTP, the tensor unit) or GPU | `grid=npu`, `grid=lite`, `grid=full` |
| ZeroSR's accumulator | No | GPU | `temporal=1`, `tsr=1` |
| **Neuron+** | **No.** It matches tiles between two frames, fits a camera and draws along the motion, by fixed rules | NPU (four HVX vector threads) | `fg=neuron` |
| **ReallyZero** (the ZeroFG library) | No | GPU | `fg=gpu` |

So "the network on the NPU" is ZeroSR's alone. Neuron+ uses another part of the same chip, and the two can work at the same time.

## In short

At 1280 × 720 to 1920 × 1080, in milliseconds, 2026-12-23. The GPU column is at 692 MHz, its highest clock:

| Work | NPU | GPU |
|---|---:|---:|
| ZeroSR's network, alone | 0.96 | 1.6 (Lite), 3.3 (Full) |
| ZeroSR without the network: spatial only / with the accumulator | | 0.30 / 1.17 |
| One generated picture, slow pan | 7.0 | 2.8 |
| Three generated pictures, slow pan | 10.5 | 6.7 |
| One generated picture, fastest pan | 11.9 (was 24.1) | gives up on most pairs |

The GPU column is time the game cannot use, the NPU column is not. That is the reason for the NPU path: it takes longer for a pair and
leaves the GPU to the game.

## Fast camera turns

Until Zero 08 a fast turn made a pair three to four times as expensive as a slow pan. At 40 fps, where a pair has 25 ms, single
pairs did not fit at all.

![Milliseconds a pair for eight camera movements, before and now. Slow pan 6.8 and 7.0, medium 14.5 and 7.1, fast 20.7 and 9.2, fastest 24.1 and 11.9, flick 22.6 and 10.7, diagonal 20.8 and 9.0, looking up 21.2 and 11.3, walking and turning 21.2 and 11.3.](../figures/pans.svg)

Median / longest pair in ms, ×2, mode 70, NPU level 1, four workers, the worker alone. Recordings of Skyrim at 40 fps, 39 pairs each,
2026-12-23. "Twice as far" uses every second frame, which is the same turn at 20 fps; those figures of Zero 09 are from the build before its last
change, which made fast movements another 1 to 3 % cheaper.

| Camera | 1080p, Zero 08 | 1080p, Zero 09 | Twice as far, Zero 08 | Twice as far, Zero 09 | 720p, Zero 08 | 720p, Zero 09 |
|---|---:|---:|---:|---:|---:|---:|
| Slow pan, 40 % stick | 6.8 / 7.5 | 7.0 / 7.9 | 7.7 / 8.5 | 7.7 / 8.4 | 3.1 / 3.6 | 3.2 / 3.8 |
| Medium pan, 55 % | 14.5 / 17.8 | 7.1 / 7.7 | 17.9 / 18.6 | 7.3 / 8.2 | 3.9 / 9.2 | 3.7 / 5.5 |
| Fast pan, 85 % | 20.7 / 23.1 | 9.2 / 11.2 | 22.8 / 24.9 | 10.8 / 13.5 | 11.3 / 12.5 | 5.2 / 6.2 |
| Fastest pan | 24.1 / 28.9 | 11.9 / 16.1 | 26.3 / 30.0 | 14.9 / 18.2 | 12.6 / 15.5 | 6.5 / 8.4 |
| Flick from rest | 22.6 / 29.1 | 10.7 / 16.7 | 25.4 / 30.4 | 13.9 / 18.4 | 12.0 / 15.6 | 5.8 / 9.0 |
| Diagonal | 20.8 / 22.4 | 9.0 / 10.6 | 22.9 / 24.3 | 11.0 / 14.1 | 11.7 / 12.9 | 5.2 / 6.1 |
| Looking up | 21.2 / 21.9 | 11.3 / 12.0 | 21.1 / 28.3 | 11.4 / 11.8 | 4.4 / 12.7 | 4.3 / 6.5 |
| Walking and turning | 21.2 / 22.2 | 11.3 / 11.9 | 29.5 / 30.5 | 15.5 / 16.4 | 10.0 / 10.5 | 5.5 / 5.8 |

Of the 273 pairs at 1080p in the seven recordings faster than the slow pan, 230 took longer than one frame at 60 fps (16.7 ms) and 20 longer than one at 40 fps
(25 ms) with Zero 08. With Zero 09 it is 1 and none.

### In the game

Skyrim at 40 fps, 720p to 1080p, the right stick held for five seconds, both workers in the same session and place. The game's own counter over 120 pairs, average / longest in ms, ×2:

| Stick | Zero 08 | Zero 09 |
|---|---:|---:|
| 55 % | 16.8 / 21.5 | 8.2 / 10.4 |
| 70 % | 18.1 / 22.1 | 7.5 / 9.1 |
| 85 % | 20.9 / 22.6 | 9.3 / 11.2 |
| Full | 22.6 / 38.2 | 12.3 / 15.7 |

What reaches the panel in a full-stick pan, by SurfaceFlinger's present times. At 120 Hz every refresh should show a new picture with ×3. Two runs each,
the worker files swapped in between:

| | Pictures | On time | One refresh late | Later | Longest gap |
|---|---:|---:|---:|---:|---:|
| ×3, Zero 08 | 607 | 502 (83 %) | 62 | 43 | 41.7 ms |
| ×3, Zero 09 | 708 | 695 (98 %) | 13 | 0 | 16.7 ms |

Three source frames at 40 fps leave 25 ms for a pair. The old worker needed 28 to 29 ms there, the new one 15 to 16. With ×2 both kept up: 80 pictures a second,
one or two refreshes apart, as 80 pictures on a 120 Hz panel have to be.

**Slow pans** cost the same with both workers: 7.2 to 7.7 ms at 40 % stick when alternated in one spot. The counter can read as little as 4.5 ms there,
the same as standing still. That depends on the view, not on the worker.

### Where the time went

In the fastest pan at 1080p (medians of each step, so they don't add up exactly to the median pair). From the build before the last change:

| Step | Zero 08 | Zero 09 |
|---|---:|---:|
| Take in the frame, shrink it | 0.56 | 0.55 |
| Search, fit the camera, find what stays with the screen | 14.36 | 4.59 |
| Plan the drawing | 0.77 | 0.77 |
| Draw one picture | 7.68 | 5.82 |
| Hand it over | 0.19 | 0.19 |

The turn itself was not the problem. Once the worker recognizes one, it fits a camera and looks for a weapon or hand that stays with
the screen, and that search read its images one byte at a time from memory without a cache. The
[engine's notes](../../zerofg/bench/resident/README.md#fast-camera-turns) list each cause and its change.

**The picture is as good as before.** Of 2,146 pairs from 29 recordings, 774 changed. Against the real frame in between, the change is
+0.001 dB on average, between −0.47 and +1.47 dB for single pairs. No scene cut is judged differently. The camera was lost in one pair that
Zero 08 solved and found in one that it did not.

**What limits it now.** Only the drawing repeats for every generated picture, so in the fastest pan each further one costs 4.5 ms at 1080p
([table below](#neuron-by-size-multiplier-and-setting)). The search is spread over some twenty steps, none of which stands out.

## ZeroSR's network on the NPU

Median of the call, the two fixed networks of Zero 08, 400 calls one after the other, 2026-12-23:

| Source → output | Network | Alone | Beside Neuron+, median | Beside Neuron+, one in twenty |
|---|---|---:|---:|---:|
| 960 × 540 → 1920 × 1080 | ZeroSR20 | 0.65 | 0.8 | 7 to 13 |
| 1280 × 720 → 1920 × 1080 | ZeroSR15 | 0.96 | 1.1 | 7 to 13 |

**Beside Neuron+ a call either hardly notices or waits for a whole pair.** Both use the NPU's local memory, and Neuron+ holds it from the start of a pair to its end.
In this test Neuron+ worked without a pause, which is the worst case: 7 ms is a pair of the slow pan, 13 ms one of the fastest. So a cheaper pair also
shortens the longest wait of the upscaler. In a game the two are scheduled around each other.

Other sizes need the general network. From two older trials (2026-12-20), where the fixed ones took 0.49 (540p) and 0.78 to 0.95 ms (720p). The [HTP page](HTP.md) has the
method:

| Source → output | Network | Milliseconds |
|---|---|---:|
| 1024 × 768 → 1024 × 960 | Grid Lite | 1.42 |
| 1440 × 810 → 1920 × 1080 | Grid Lite | 2.02 |
| 1536 × 864 → 2048 × 1152 | Grid Lite | 2.31 |
| 1920 × 1200 → 2560 × 1600 | Grid Lite | 3.69 |
| 2880 × 1620 → 3840 × 2160 | Grid Lite | 9.73 |

- **The fixed 1.5× and 2× networks are the cheapest.** 810p has only 1.27 times the pixels of 720p but took 2.1 times as long in the same trial: that ratio needs the
  general network.
- **The way there and back** adds to it: for 810p the whole round trip is 3.4 ms, with 2.0 of it in the network.
- **Starting it** took 0.3 to 0.7 s.

## ZeroSR on the GPU

GPU time a frame to 1920 × 1080 in milliseconds, a moving picture (Skyrim), Zero 08's code, 692 MHz, DD-Turnip 1.8.0, 2026-12-23. All with the accumulator:

| Setting | From 960 × 540 | From 1280 × 720 | From 1440 × 810 |
|---|---:|---:|---:|
| `grid=off`, and what is left on the GPU with `grid=npu` | 0.93 | 1.17 | 1.28 |
| `grid=lite` | 1.78 | 2.76 | 3.25 |
| `grid=full` | 2.46 | 4.48 | 5.42 |
| so the network alone, Lite / Full | 0.8 / 1.5 | 1.6 / 3.3 | 2.0 / 4.1 |

With `grid=npu` the GPU also has to hand the source over and take the result back, which is not in this table.

The network runs at source size, so it costs more the larger the *source* is. Full takes about twice as long as Lite.

What the other settings do, from 720p:

| Setting | Milliseconds |
|---|---:|
| `temporal=0` (spatial only): off / Lite / Full | 0.30 / 1.79 / 3.48 |
| `tsr=0`, the older four-phase resolve, `grid=off` | 0.79 |
| `temporal=1`, the accumulator, `grid=off` | 1.17 |
| the same without sharpening (`sharp=0`) | 1.17 |

At 615 MHz, the clock the Thor's GPU keeps under a lighter load, everything takes about 1.1 times as long: 1.30 ms for the accumulator from 720p. [Its steps](../TEMPORAL.md#what-it-costs).
The Temporal Detail filter of the older resolve is 0.02 to 0.04 ms ([measured here](DETAIL.md)). DroidDeck's own scalers, for comparison: FSR 1.08 ms, Snapdragon GSR
0.31 ms, at 692 MHz (2026-12-04).

## Neuron+ by size, multiplier and setting

Median / longest pair in ms, mode 70, level 1, four threads, 39 pairs each, 2026-12-23:

| Output, camera | ×2 | ×3 | ×4 |
|---|---:|---:|---:|
| 1280 × 720, slow pan | 3.2 / 3.5 | 4.0 / 4.3 | 4.7 / 5.3 |
| 1280 × 720, walking and turning | 5.5 / 5.8 | 6.8 / 7.2 | 8.0 / 8.5 |
| 1280 × 720, fastest pan | 6.5 / 8.9 | 8.8 / 10.7 | 10.7 / 13.4 |
| 1920 × 1080, slow pan | 7.1 / 7.7 | 8.4 / 9.3 | 10.5 / 11.5 |
| 1920 × 1080, walking and turning | 11.3 / 11.8 | 14.2 / 15.0 | 17.2 / 18.2 |
| 1920 × 1080, fastest pan | 12.1 / 16.0 | 16.6 / 22.6 | 20.9 / 27.9 |

A pair has 33 ms at 30 fps, 25 ms at 40 fps and 16.7 ms at 60 fps. On the 120 Hz panel that is ×4, ×3 and ×2, and every one of them fits, with little to
spare for ×2 at 60 fps in the fastest pan.

The settings, 1080p, ×2, median:

| Setting | Slow pan | Fastest pan |
|---|---:|---:|
| **Default: mode 70, four threads, level 1** | **7.1** | **12.0** |
| `neuron_corner=2` / `3` (lower power levels) | 7.3 / 8.1 | 12.8 / 14.0 |
| `neuron_workers=3` / `2` / `1` | 8.5 / 11.1 / 19.0 | 14.9 / 18.2 / 31.9 |
| `neuron_mode=64`, `67`, `69` | 6.4 to 6.5 | 10.1 |
| `neuron_mode=60` | 6.0 | 8.7 |
| `neuron_mode=52` | 6.0 | 6.6 |

The lower modes are older versions of the method, kept for comparison. They are cheaper because they do less, above all in turns.

## ReallyZero on the GPU

ZeroFG 1.3.0 as DroidDeck has it, GPU time a pair by timestamps, alone, 692 MHz, DD-Turnip 1.8.0, 20 pairs each, median / longest in ms, 2026-12-23:

| Output, camera | ×2 | ×3 | ×4 |
|---|---:|---:|---:|
| 1280 × 720, slow pan | 1.74 / 1.96 | 2.67 / 2.83 | 3.65 / 3.78 |
| 1280 × 720, fast pan | 1.76 / 1.97 | 2.72 / 2.92 | 3.71 / 3.89 |
| 1920 × 1080, slow pan | 2.77 / 3.28 | 4.69 / 5.24 | 6.67 / 7.19 |
| 1920 × 1080, fast pan | 2.88 / 3.38 | 4.91 / 5.42 | 6.96 / 7.47 |

Its cost hardly depends on the speed of the camera. At 1080p finding the motion takes 0.7 ms, every picture 1.9 to 2.1, with 1.7 of that in the final drawing, and
keeping the frame for the next pair 0.14.

**In the fastest pan it gives up.** There it showed the newer real frame again instead of a generated one in 12 of 20 pairs, which costs less but is no frame
generation. In the fast pan that was 1 of 20. Neuron+ drew a picture in between for all 20 pairs of the fastest pan.

**Alone, the GPU is faster. With a game, that is not what counts.** A second GPU job running beside frame generation got this much more done
with Neuron+ (mode 46) than with ReallyZero, median of six pairs of runs, older versions of both:

| Output | ×2 | ×3 | ×4 |
|---|---:|---:|---:|
| 1280 × 720 | +13 % | +15 % | +16 % |
| 1920 × 1080 | +26 % | +38 % | +46 % |

From the [Neuron+ results](https://github.com/daniel-h-0/zerofg-neuron-plus/blob/main/RESULTS.md#cost-of-one-warm-pair).

## Which settings change the cost

| Setting | Effect |
|---|---|
| Output size | The largest one for frame generation and for the accumulator: 1080p has 2.25 times the pixels of 720p |
| Source size | The largest one for the network, on either chip |
| Ratio 1.5× or 2× | Uses a fixed network on the NPU, much cheaper than any other ratio |
| `grid` | On the GPU, Full takes about twice as long as Lite. `npu` moves nearly all of it off the GPU |
| Multiplier | Only the drawing repeats: 1.3 to 4.5 ms for each further picture at 1080p with Neuron+, 2 ms with ReallyZero. Search and camera are paid once a pair |
| How fast the camera turns | Neuron+ only: at most about 1.7 times a slow pan now (×2), three to four times before |
| `neuron_workers`, `neuron_corner` | Threads and power level. Four threads at level 1 is the fastest and the default |
| `sharp`, `temporal_detail` | Next to nothing |

## Still to be measured

- Other games than Skyrim in fast turns
- The v81 worker for newer chips, which has not run on any device
- How much a game gains today from frame generation on the NPU instead of the GPU, with current versions of both
