# Tide · 1.5× detail and rapid skips · 31 December 2026 UTC

**[Swell](SWELL.md) follows this trial.** Use Tide as its native
control. Keep the shipping profiles unchanged.
Tide improves both directions of the
fast diagonal that split the [Coast](COAST.md) results. Its remaining
shortfalls include less sharp contrast than Balanced, a cycle error
increase on another diagonal and no reduction in mistakes on two
additional sets of rapid skips.

This is a four-phase history change with the existing spatial weights.
The GPU path and integer path both ran under software Vulkan. The latter
uses recorded or reconstructed on-time worker replies. The phase tests
use the integer path. These results say nothing about a non-jittered
source or the likelihood of a late reply on a device.

## What changed

On the reverse pan the horizontal speed estimate repeatedly swung
between about 0.8 and 1.9 pixels per frame. Extrapolating it further
hurt the picture. Tide keeps a second estimate from the observed
translation and uses it to place history taps when a fast, coherent
diagonal has recently shown disagreement. The contribution falls away
on a reversal, a loss of agreement or a phase correction. It fades
in over six to eight tiles of spacing on the shorter sampling axis.
Scale weighting is continuous around 1.5×. Filtering every estimate
instead increased cycle error on averaged inputs.

The phase pass reuses the spare component of the forecast and the
two recovery velocity channels while the recovery counter is zero.
The vertex shader adjusts the sampling displacement. The flow that
votes on the next phase stays separate. Neither full-resolution
fragment shader changed.

A possible missed picture has to explain the jitter shift as well
as the camera motion. Test it against both a normal step and a
double-speed step with unchanged phase. During recovery, allow a
higher accumulated cost only with a wider lead over the alternative.
If measured motion points against the predicted velocity, require
at least three observations to use that wider allowance. Without that
check the last frame of long interruption 27 chose a different wrong
phase and raised image error despite an unchanged miss count.

## Sharp inputs in both directions

The 720p to 1080p test uses the same 192 validation patches in each
direction, 12 moving arrivals and 20% sharpening. Forward moves
(+1.25, −0.5) output pixels per arrival. Reverse negates both axes.
Errors are RMS in 8-bit luma units. Adjacent measures error changes
between frames and cycle measures changes over four arrivals. Fine
measures texture error. Contrast measures target-aligned high frequency
response. A perfect match gives 1. Added grain cannot earn credit
merely by having high local variance.

| Direction | Path | Method | Image ↓ | Adjacent ↓ | Cycle ↓ | Fine ↓ | Contrast ↑ |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: |
| Forward | Lab 13 | Lab 13 Full | 4.83527 | 4.75549 | 4.79503 | 4.49949 | 0.27108 |
| Forward | GPU | Balanced | 4.01170 | 3.49398 | 4.46531 | 4.11837 | 0.39026 |
| Forward | GPU | Flint | 3.82184 | 3.04677 | 2.97511 | 4.02079 | 0.31457 |
| Forward | GPU | Tide | 3.75505 | 2.90485 | 2.79647 | 3.91296 | 0.33259 |
| Forward | Integer | Balanced | 3.98495 | 3.47993 | 4.44304 | 4.10418 | 0.40130 |
| Forward | Integer | Flint | 3.79311 | 3.02695 | 2.95711 | 3.98778 | 0.32456 |
| Forward | Integer | Tide | 3.72544 | 2.88370 | 2.77171 | 3.87691 | 0.34261 |
| Reverse | Lab 13 | Lab 13 Full | 3.67292 | 3.49971 | 3.08377 | 4.04008 | 0.32735 |
| Reverse | GPU | Balanced | 3.63807 | 3.59691 | 3.64218 | 3.93640 | 0.39906 |
| Reverse | GPU | Flint | 3.69869 | 3.30085 | 2.89486 | 3.94324 | 0.33356 |
| Reverse | GPU | Tide | 3.59418 | 2.95472 | 2.53052 | 3.83263 | 0.34442 |
| Reverse | Integer | Balanced | 3.61656 | 3.57859 | 3.64217 | 3.92014 | 0.41022 |
| Reverse | Integer | Flint | 3.67453 | 3.28664 | 2.89687 | 3.91212 | 0.34372 |
| Reverse | Integer | Tide | 3.57004 | 2.93664 | 2.52674 | 3.79778 | 0.35456 |

Against [Flint](FLINT.md), Tide recovers 23.5–23.8% of the gap to
Balanced’s forward contrast and 16.3–16.6% in reverse. Divide the
increase over Flint by the difference between Balanced and Flint.
On these two sharp pans Tide beats Lab 13 Full on all five measures.
Tide’s sharp contrast remains 13.6–14.8% below Balanced.

Only the fast diagonal changes on the original six and expanded nine
pans. With the integer worker, pooled sharp cycle error goes from
1.66821 to 1.61429 on six and 3.64555 to 3.62933 on nine. GPU cycle
error falls from 1.67796 to 1.62595 and 3.69368 to 3.67814 respectively.
Every averaged 720p output matches Flint exactly, including the reversal.
So do 48 small signed pans, 16 intermediate-size replays, 36 delivery
order controls and 216 scale checks at nine widths. For the scales we
also matched the saved histories and phase streams.

**Check a second direction before promoting.** On two other validation
mosaics with new trajectories, the integer path improved or tied image,
adjacent and fine error in all four cases. At (−1, +0.75) cycle error
rose from 2.21729 to 2.24721 (+1.35%) while aligned contrast rose from
0.46070 to 0.47005. The forward pan on sheet 2 matched the control.
These are additional checks on reused material. Keep them out of the
original six and nine averages.

## Recovery

Count every wrong displayed phase from the first affected arrival
through frame 31. Report any earlier mistakes separately. A skipped
source picture is never scored as a delivered frame.

| Delivery | Clips | Coast Recovery | Tide |
| --- | ---: | ---: | ---: |
| Rapid skips in the paired release test | 16 | 35 | 24 |
| Earlier rapid sequence | 8 | 9 | 7 |
| Triple and split bursts | 32 | 52 | 50 |
| Queued, mixed and caught releases | 48 | 26 | 26 |
| Reordered paired releases | 32 | 5 | 5 |
| Stalls in the acceleration control | 24 | 16 | 16 |
| All established disruptions including the above | 552 | 379 | 364 |
| Other patches, same rapid pattern | 16 | 24 | 24 |
| Other patches, closer double skips | 16 | 32 | 32 |

Six of 552 established clips change. Each has fewer wrong labels and
lower post-event image error. In the paired rapid set the number of
clean recoveries rises from seven to eight. All 91 pre-event misses
remain. The two extra sets use disjoint patches from the same bank.
Tide matches all 32 Coast Recovery displays and leaves 56 post-event
misses. These are controlled source delivery patterns, not device
scheduling measurements.

## Reproduce

Use Python 3.11+ with NumPy from the ZeroSR integration directory.
The first command checks the [observations](evidence/temporal/recurrent-30/tide.json)
against the earlier pinned programs and prints the scores. For a local
redraw, follow [Focal](FOCAL.md#replay) and [Coast](COAST.md#build-and-replay)
for the inputs, worker and reference executables. Use a new output
directory and a new executable path.

```sh
python3 temporal_bench/tide_results.py
python3 temporal_bench/recurrent_tide.py "$out" --tools "$ndk/shader-tools/linux-x86_64"
LIVE_REPLAY=0 ZERO_POST_MOTION=0 REPLAY_DRIVER=0 sh "$out/temporal_bench/build_chain.sh" "$cpp" "$tide"
python3 temporal_bench/tide_results.py --replay "$bank" "$worker" "$full" "$balanced" "$recovery" "$tide"
```

The redraw covers the 720p motion series, the new reverse controls,
all 552 disruptions and 32 additional rapid tests. The checker also
validates the stored scale, order, spacing and small-pan observations.
For the two added mosaics the control labeled `coast_worker` means
Coast Recovery. On older 720p observations that key remains the
combined Coast experiment. Read `flint_worker` and `flint_gpu` for
Coast Recovery on those pans. The original replay confirmed they match.
Sintel © Blender Foundation, www.sintel.org, CC BY 3.0.

## Native qualification

Offline Turnip compilation for an emulated Adreno 740 reports 24
registers, four waves and no private loads or stores for each fragment
stage. Phase instructions rise from 4,163 to 4,428. The full-resolution
accumulation and display stages remain at 4,551 and 4,679 instructions.

Tide and Coast Recovery were built against DroidDeck `cc7a51d`, ZeroFG
`1e4b887` and NDK 28.2.13676358. Both linked all four pinned shaders and
reproduced the scored host executable from the Android source tree.
All 116 native route checks passed on Tide. The two trials differ in
two shader headers. Their matched comparisons share the same reference
and 16 shared files, including the two DSP architectures. Only the
compositor and its paired probe differ between the matched trials.
Independent Hexagon builds produced different worker bytes, so use the
matched copies for A/B tests.

Before promotion, check the steeper diagonal and rapid skips on more
content, run paired GPU and on-time, late and missing worker replies
on hardware, inspect scene changes and UI, and measure sustained time,
energy and presentation with and without generation. Preserve the
current shipping build as the rollback. No signing or device deployment
is part of this trial.
