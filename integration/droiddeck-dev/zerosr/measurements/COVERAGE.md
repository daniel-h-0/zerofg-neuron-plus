# When the NPU misses a correction · 26 December 2026

These are the original plain-base results. The subsequent
[edge correction on spatial misses](MISSED.md) narrows the gap to GPU.

Choose ZeroSR GPU if you need consistent results while the game changes
resolution. For steady sizes, compare ZeroSR NPU at 0% if you can afford
a frame of latency. Check the fraction of **source draws with a
matched correction**. A fast inference time alone doesn't answer that.
If corrections keep dropping out and fine detail shimmers, compare GPU
on the same pan. The tests below give no universal threshold for switching.

In a matching development build use **Checks → Measure 15 seconds**.
[The S5 counters](../app/TESTING.md) measure changes between adjacent
draws and the longest stretch without a correction inside each observed
interval. For six draws with three hits, alternating hits and misses give
five changes and a one-frame gap. Three hits followed by three misses
give one change and a three-frame gap. The counters omit pairs across
intervals. The simulated comparisons below have a complete sequence, so
they also count the transition into the first scored draw.

## What changed on the same pictures

We replayed the [four input types](SOURCES.md) at 1280 × 720 on the
laptop. For each of 24 trajectories we kept the pictures, timestamps,
labels and integer reference corrections fixed. Selected packets have a
stale source ID. The compositor must display the correct base picture
without applying that packet. The full-coverage endpoint matched the
earlier NPU reference, including every output hash. In single-frame mode
every individual picture matched the corresponding endpoint. With
jitter the history can carry effects between frames.

Below are paired mean changes in image / motion RMS error versus **GPU
in the same mode**. Negative is better. Each row has 24 camera pairs,
564 scored frames per input type. Single frame uses zero extra sharpening.
Four phases use 20% on display. Hit counts exclude warmup.

| Direct render | Matched | Single frame % | Four phases % |
|---|---:|---:|---:|
| Every frame | 564 | −3.13 / −4.45 | −2.08 / −4.17 |
| Miss one per clip | 540 | −2.78 / −3.02 | −1.88 / −3.63 |
| Miss every 16th | 528 | −2.62 / −2.18 | −1.80 / −3.44 |
| Miss every eighth | 494 | −2.14 / −0.32 | −1.50 / −2.69 |
| Same count, shuffled | 494 | −2.13 / −0.75 | −1.49 / −2.77 |
| Miss every fourth | 423 | −1.20 / +3.09 | −0.95 / −1.33 |
| Alternating | 282 | +0.69 / +9.79 | +0.15 / +1.25 |
| Half, shuffled | 282 | +0.69 / +5.23 | +0.18 / +0.58 |
| Half, two gaps | 282 | +0.72 / +2.15 | +0.40 / +0.09 |
| No correction | 0 | +4.33 / +4.84 | +2.69 / +3.58 |

With one miss per clip, single-frame motion still beat GPU on 23/24
direct renders. Alternating missed and matched corrections won on 1/24.
For the three half-coverage runs, correction state changed **564, 295
and 96** times, counting the transition into the first scored picture.
Their single-frame image errors were nearly equal. The difference in
motion is why a counter of completed jobs or even one coverage percentage
can't predict flicker. The shuffled schedules also match warmup counts.
The two-gap run matches only scored coverage.

## Sensitivity to the source

| Single-frame motion vs GPU | Full coverage | Miss one per clip | Miss every eighth | Alternating | Two gaps |
|---|---:|---:|---:|---:|---:|
| Direct | −4.45% | −3.02% | −0.32% | +9.79% | +2.15% |
| 2 × 2 coverage | −2.20% | −0.24% | +3.56% | +16.08% | +2.62% |
| Soft | −1.19% | +9.91% | +26.72% | +78.92% | +20.43% |
| Native | −2.98% | −1.60% | +0.97% | +10.08% | +1.33% |

The soft scenes start with very little motion error. Mean motion RMS
was 0.887 on GPU, 0.870 with every reply, 0.917 missing one per clip
and 1.287 alternating. The percentages average each paired change
before pooling. They are sensitive to very small denominators.

History reduced the penalty of a miss on most of these inputs. That
doesn't warrant enabling jitter to mask misses. Even the fully covered
soft jittered output had 1.232 motion RMS. Use jitter when the game's
projection and source content benefit from it.

## Verification

[2,112 replays](evidence/temporal/replies-26.json) cover eleven schedules
including one hit in four. From the ZeroSR root, reproduce the comparisons
against GPU and then against the same NPU route with every correction.

~~~sh
python3 temporal_bench/reply_pairs.py measurements/evidence/temporal/replies-26.json
python3 temporal_bench/reply_pairs.py measurements/evidence/temporal/replies-26.json --against all
~~~

The reader checks the source manifest, scorer, schedule digest, lock
counts, full-coverage scores and hashes. To generate a case use the
[reply injection runner](../temporal_bench/README.md#qualifying-spatial-defaults)
at the same zero-based camera index as the source sweep. It also checks
the displayed source order and cumulative correction count on each draw,
including the drain. These are simulated misses. This experiment doesn't
measure the Thor's deadline behavior, scheduling, scanout or frame rate.
