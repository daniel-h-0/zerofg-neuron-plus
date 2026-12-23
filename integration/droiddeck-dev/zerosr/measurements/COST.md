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

At 1280 × 720 to 1920 × 1080, in milliseconds:

| Work | NPU | GPU |
|---|---:|---:|
| ZeroSR's network, alone | 0.8 to 0.95 | about 3.1 (Lite), about 6.4 (Full) |
| ZeroSR's network beside Neuron+ | 1.32 | |
| ZeroSR without the network: spatial only / with the accumulator | | 0.34 / 1.22 |
| One generated picture at 1080p | 6.9 in a slow pan, 12.2 in the fastest (was 24.1) | 3.8 over recorded games |

The GPU column is time the game cannot use, the NPU column is not. That is the reason for the NPU path: it takes longer for a pair and
leaves the GPU to the game.

## Fast camera turns

Until Zero 08 a fast turn made a pair three to four times as expensive as a slow pan. At 40 fps, where a pair has 25 ms, single
pairs did not fit at all.

![Milliseconds a pair for eight camera movements, before and now. Slow pan 6.8 and 6.9, medium 14.5 and 7.2, fast 20.7 and 9.2, fastest 24.1 and 12.2, flick 22.6 and 10.9, diagonal 20.8 and 9.1, looking up 21.2 and 11.2, walking and turning 21.2 and 11.2.](../figures/pans.svg)

Median / longest pair in ms, ×2, mode 70, NPU level 1, four workers, the worker alone. Recordings of Skyrim at 40 fps, 39 pairs each,
2026-12-23. "Twice as far" uses every second frame, which is the same turn at 20 fps.

| Camera | 1080p, Zero 08 | 1080p, now | Twice as far, Zero 08 | Twice as far, now | 720p, Zero 08 | 720p, now |
|---|---:|---:|---:|---:|---:|---:|
| Slow pan, 40 % stick | 6.8 / 7.5 | 6.9 / 7.6 | 7.7 / 8.5 | 7.7 / 8.4 | 3.1 / 3.6 | 3.1 / 3.7 |
| Medium pan, 55 % | 14.5 / 17.8 | 7.2 / 7.7 | 17.9 / 18.6 | 7.3 / 8.2 | 3.9 / 9.2 | 3.7 / 5.7 |
| Fast pan, 85 % | 20.7 / 23.1 | 9.2 / 11.3 | 22.8 / 24.9 | 10.8 / 13.5 | 11.3 / 12.5 | 5.3 / 6.5 |
| Fastest pan | 24.1 / 28.9 | 12.2 / 16.1 | 26.3 / 30.0 | 14.9 / 18.2 | 12.6 / 15.5 | 6.8 / 8.6 |
| Flick from rest | 22.6 / 29.1 | 10.9 / 16.8 | 25.4 / 30.4 | 13.9 / 18.4 | 12.0 / 15.6 | 5.9 / 8.9 |
| Diagonal | 20.8 / 22.4 | 9.1 / 11.1 | 22.9 / 24.3 | 11.0 / 14.1 | 11.7 / 12.9 | 5.4 / 6.5 |
| Looking up | 21.2 / 21.9 | 11.2 / 11.9 | 21.1 / 28.3 | 11.4 / 11.8 | 4.4 / 12.7 | 4.3 / 6.4 |
| Walking and turning | 21.2 / 22.2 | 11.2 / 11.7 | 29.5 / 30.5 | 15.5 / 16.4 | 10.0 / 10.5 | 5.5 / 5.8 |

Of the 273 pairs at 1080p in the seven recordings faster than the slow pan, 230 took longer than one frame at 60 fps (16.7 ms) and 20 longer than one at 40 fps
(25 ms) with Zero 08. Now it is 1 and none.

Where the time went in the fastest pan at 1080p (medians of each step, so they don't add up exactly to the median pair):

| Step | Zero 08 | Now |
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

**What limits it now.** Only the drawing repeats for every generated picture. From the table, ×3 in the fastest pan should take about
18 ms and ×4 about 24 ms. Those two are calculated, not measured.

**In the game**, only Zero 08 has been timed so far (Skyrim, 40 fps, ×2, 720p to 1080p): 4.5 ms standing still or turning slowly, 18 to 21 ms from 55 %
stick upwards, 29 ms at worst. That is the game's own counter. For slow pans it reads lower than the replay above, and why is still open.

## ZeroSR's network on the NPU

Alone on the NPU, no frame generation, median of the call. Two trials: the fixed networks in the first, all Grid Lite rows and 720p again in the
second (2026-12-20). The [HTP page](HTP.md) has the method, the p95 and the build.

| Source → output | Network | Milliseconds |
|---|---|---:|
| 960 × 540 → 1920 × 1080 | ZeroSR20 | 0.49 (first trial) |
| 1280 × 720 → 1920 × 1080 | ZeroSR15 | 0.78 (first trial), 0.95 (second) |
| 1024 × 768 → 1024 × 960 | Grid Lite | 1.42 |
| 1440 × 810 → 1920 × 1080 | Grid Lite | 2.02 |
| 1536 × 864 → 2048 × 1152 | Grid Lite | 2.31 |
| 1920 × 1200 → 2560 × 1600 | Grid Lite | 3.69 |
| 2880 × 1620 → 3840 × 2160 | Grid Lite | 9.73 |

- **The fixed 1.5× and 2× networks are the cheapest.** 810p has only 1.27 times the pixels of 720p but took 2.1 times as long in the same trial: that ratio needs the
  general network.
- **Beside Neuron+** the call takes 1.32 ms at 720p and 1.01 ms at 540p.
- **The way there and back** adds to it: for 810p the whole round trip is 3.4 ms, with 2.0 of it in the network.
- **Starting it** took 0.3 to 0.7 s in the second trial.

## ZeroSR on the GPU

GPU time a frame to 1920 × 1080, moving picture. From the first version, with the older four-phase resolve (`tsr=0`), 2026-12:

| Setting | From 960 × 540 | From 1280 × 720 |
|---|---:|---:|
| `grid=off` | 0.82 | 1.02 |
| `grid=lite` | 2.45 | 4.11 |
| `grid=full` | 3.73 | 7.45 |
| so the network alone, Lite / Full | 1.6 / 2.9 | 3.1 / 6.4 |

On the GPU the network costs more the larger the *source* is, as it runs at source size. At 720p the full
version takes nearly half of a 60 fps frame's 16.7 ms.

Today's accumulator, 720p to 1080p, `grid=off`, 615 MHz, 2026-12-22 ([by step](../TEMPORAL.md#what-it-costs)):

| Setting | Milliseconds |
|---|---:|
| `temporal=0`, spatial only | 0.34 |
| `temporal=1` | 1.22 |

The Temporal Detail filter of the older resolve is 0.02 to 0.04 ms ([measured here](DETAIL.md)). DroidDeck's own scalers, for comparison: FSR 1.08 ms, Snapdragon GSR
0.31 ms, at 692 MHz (2026-12-04).

## Neuron+ by size and multiplier

An easy, even shift of a still picture, so this is the least a pair costs. 2026-12-16, NPU level 1, four workers.

| Output | ×2 | ×3 | ×4 |
|---|---:|---:|---:|
| 1280 × 720 | 2.46 | 3.33 | 4.01 |
| 1920 × 1080 | 4.98 | 6.83 | 8.28 |

×2 used mode 70, the other two mode 69. Another picture adds 0.7 to 1.9 ms here, and up to 5.8 ms in the fastest pan at 1080p.

## ReallyZero on the GPU

Neuron+'s older modes and ReallyZero in the same test, each alone, median per pair. It includes bringing in the new frame and the waiting. An early
version on DD-Turnip 1.2.0.

| Output | ×2 | ×3 | ×4 |
|---|---:|---:|---:|
| 1280 × 720, ReallyZero | 2.18 | 3.26 | 4.51 |
| 1280 × 720, Neuron+ mode 38 | 3.44 | 4.71 | 5.78 |
| 1920 × 1080, ReallyZero | 3.76 | 6.88 | 10.40 |
| 1920 × 1080, Neuron+ mode 38 | 7.35 | 10.53 | 12.84 |

**Alone, the GPU is faster. With a game, that is not what counts.** A second GPU job running beside frame generation got this much more done
with Neuron+ (mode 46) than with ReallyZero, median of six pairs of runs:

| Output | ×2 | ×3 | ×4 |
|---|---:|---:|---:|
| 1280 × 720 | +13 % | +15 % | +16 % |
| 1920 × 1080 | +26 % | +38 % | +46 % |

Both tables are from the [Neuron+ results](https://github.com/daniel-h-0/zerofg-neuron-plus/blob/main/RESULTS.md#cost-of-one-warm-pair).

## Which settings change the cost

| Setting | Effect |
|---|---|
| Output size | The largest one for frame generation and for the accumulator: 1080p has 2.25 times the pixels of 720p |
| Source size | The largest one for the network, on either chip |
| Ratio 1.5× or 2× | Uses a fixed network on the NPU, much cheaper than any other ratio |
| `grid` | On the GPU, Full takes about twice as long as Lite. `npu` moves nearly all of it off the GPU |
| Multiplier | Only the drawing repeats. Search and camera are paid once a pair |
| How fast the camera turns | Neuron+ only: at most about twice a slow pan now, three to four times before |
| `neuron_workers`, `neuron_corner` | Threads and power level. Four threads at level 1 is the fastest and the default |
| `sharp`, `temporal_detail` | Next to nothing |

## Still to be measured

On the Thor, with today's builds and one after the other at known clocks. The [cost bench](../cost_bench/README.md) runs all but the first
point without a game:

- Neuron+ in play with the new worker, and the last change to it (vector code for strips at the picture's edge), which is in no figure above
- ×3 and ×4 in fast turns; modes, threads and power levels
- ZeroSR on the GPU with today's accumulator, for `grid=off`, `lite` and `full` from 540p, 720p and 810p
- ReallyZero in its current version at ×2 to ×4, by step and in fast turns
