# Coast · Fractional motion and two-pause recovery · 31 December 2026 UTC

**Use Coast recovery only for the next native comparison.** It keeps
[Flint](FLINT.md)’s motion shaders and changes only the phase decision.
It retains the stall result and removes 31 wrong phase labels on the
paired releases. Keep the diagonal correction experimental. When we
reversed the pan at 720p the loss outweighed the forward gain.

In the tables, **Coast** means the combined experiment. For the
recovery-only trial read the Flint column for the normal pans and the
Coast column for disruptions. All 40 normal 720p replays matched Flint
on display and phase, including the reversed diagonal. All 552
disruptions reproduced Coast’s display, phases and per-arrival errors.
On the separate nine-scale sweep, the recovery-only trial reproduced
all 216 displays, stored histories and phase streams from Flint.
The shipping profiles and spatial weights are unchanged.

## What changed

The phase pass compares a one-step resume with a three-step catch-up
after exactly two repeats. Flint required the queued match to cost
less than 69% of the other match. Coast relaxes that threshold up to
97% only as the hypotheses separate over 0.18–0.32 input pixels **and**
the measured motion favors the queue. Flat pairs keep the original
decision. This reuses both costs and adds no texture fetch. The votes
and phase history remain in the existing eleven-texel layout.

For a complete, correctly labeled cycle, the quad vertex shader adds up
to 1.6% to estimated displacement on fast diagonals near 1.5×. It leaves
the raw flow used by the next phase decision alone. The 8 × 5 motion
samples come from 16-pixel tiles. The correction fades in over three to
six tiles of spacing on the less sampled axis. The scale and motion
weights vary continuously. The display and accumulation fragment
binaries match Flint exactly. The four-phase history and phase vote
are both part of this experiment.

An earlier pixel shader needed 37 registers and allowed two waves.
Using the vertex calculation restores four waves. Without the spacing
limit the vertex version raised pooled cycle error by up to 0.47% on
the small sweeps. These development trials informed the design.

## Moving detail

Both routes ran in software Vulkan at 20% sharpening. The integer
route uses on-time portable knot replies. The six original sharp
720p → 1080p pans are a subset of nine, each with 192 Sintel patches
and twelve moving frames. See [Glide](GLIDE.md) for the metric definitions.
Lower is better for RMS in 8-bit luma codes. Contrast is detail aligned
to the target, where one matches it.

| Original sharp | Image | Adjacent | Cycle | Fine | Contrast |
|---|---:|---:|---:|---:|---:|
| Lab 13 Full | 3.48056 | 3.04952 | 2.38442 | 3.35988 | 0.32527 |
| Balanced GPU | 3.30308 | 2.78415 | 2.49182 | 3.17280 | 0.42891 |
| Flint GPU | 3.02358 | 2.33406 | 1.67796 | 3.06233 | 0.37782 |
| Coast GPU | 3.02147 | 2.33330 | 1.67567 | 3.06057 | 0.37827 |
| Balanced integer | 3.26947 | 2.76998 | 2.48086 | 3.15020 | 0.44604 |
| Flint integer | 2.97811 | 2.31252 | 1.66821 | 3.02234 | 0.39447 |
| Coast integer | 2.97595 | 2.31170 | 1.66567 | 3.02043 | 0.39492 |

The +1.25, −0.5 output-pixel pan improved all four errors and contrast
on sharp and averaged inputs on both routes. The eight other pans
including the vertical half pixel matched Flint byte for byte. This
also lowers all four errors over the nine on each footprint. On sharp
input, all-nine GPU contrast rose from 0.44103 to 0.44115 and integer
contrast from 0.44670 to 0.44681.

All 216 paired small sweeps across nine scales matched Flint on
display, stored history and phase. All 48 reversed-pan outputs and
36 order checks matched too. Spacing is too tight to enable the lead
on those inputs, so the sweep alone cannot establish transfer.

### Reversing the 720p pan

The original six sharp pans recover only 0.88% of the remaining GPU
contrast gap to Balanced and 0.86% on the integer route. That result
covers one sign of the only diagonal that changed. After freezing the
shader, we repeated the opposite direction on the same sheet of 192
patches. These are relative changes from Flint in percent. For the
first four columns lower is better. For contrast higher is better here.

| Sharp motion | Image | Adjacent | Cycle | Fine | Contrast |
|---|---:|---:|---:|---:|---:|
| GPU forward | −0.262 | −0.115 | −0.261 | −0.200 | +0.548 |
| GPU reverse | +0.915 | +1.050 | +1.510 | +0.449 | −0.766 |
| GPU pooled | +0.309 | +0.516 | +0.605 | +0.119 | −0.128 |
| Integer forward | −0.269 | −0.124 | −0.292 | −0.218 | +0.519 |
| Integer reverse | +0.937 | +1.067 | +1.509 | +0.474 | −0.778 |
| Integer pooled | +0.317 | +0.522 | +0.594 | +0.121 | −0.148 |

Averaged reverse also regresses on all five measures on both routes.
The original vertical half-pixel pan is unaffected. See the
[reverse observations](evidence/temporal/recurrent-30/coast-direction.json).
Compare both signs at the intended resolution before increasing the
lead or changing the network to compensate.

### Intermediate resolutions

These additional checks keep the same patches when changing direction
and footprint. Each row pools the two directions and both footprints
at 1.5×. Entries are percent changes in RMS vs Flint, followed by
absolute target contrast before and after. The patches are reused.

| Input | Route | Image | Adjacent | Cycle | Fine | Contrast |
|---|---|---:|---:|---:|---:|---:|
| 512 × 320 | GPU | −0.331 | −0.001 | +0.130 | −0.069 | 0.53096 → 0.53221 |
| 512 × 320 | Integer | −0.326 | −0.023 | −0.054 | −0.135 | 0.55184 → 0.55376 |
| 768 × 448 | GPU | −0.059 | +0.121 | +0.076 | −0.073 | 0.50728 → 0.50801 |
| 768 × 448 | Integer | −0.106 | +0.085 | +0.020 | −0.120 | 0.53774 → 0.53861 |

At 768 × 448 the sharp positive-X pan raised integer image error
1.315% while reversing the pan reduced it 1.553%. A larger blind test
of both directions at several real render sizes is needed before
promoting the motion correction.

## Recovery

Count wrong phase labels starting with the first disruption through
the last arrival. A clip can contribute several wrong labels.

| Worker set | Clips | Beam | Flint | Coast |
|---|---:|---:|---:|---:|
| Earlier recovery groups | 224 | 201 | 208 | 203 |
| Signal stalls | 24 | 30 | 16 | 16 |
| Resume queued | 16 | 8 | 25 | 8 |
| Resume mixed | 16 | 8 | 22 | 8 |
| Resume caught up | 16 | 10 | 10 | 10 |
| Resume rapid skips | 16 | 35 | 35 | 35 |
| Resume total | 64 | 61 | 92 | 61 |
| Exchange queued | 8 | — | 6 | 3 |
| Exchange mixed | 8 | — | 2 | 1 |
| Exchange caught up | 8 | — | 0 | 0 |
| Exchange reverse order | 8 | — | 1 | 1 |

Signal and Resume are separate from the earlier 224. Exchange changes
the velocities and pairs all four orders on eight sheets after the
rule was frozen. Seven sheets reuse patches and one is new. All four
orders start with two repeats, release, one normal step, two repeats
and a second release. Queued advances once and catch-up advances
three times. Mixed queues first. Reverse catches up first. The audit
checks that the output labels and errors agree through every common
prefix. No clip acquires a new wrong label relative to Flint. Beam
still leads on the older 224 and rapid skips remain unresolved.

## Build and replay

Static Turnip estimates for an emulated Adreno 740 put the phase,
accumulation and display fragments at 24 registers, four waves and
zero private loads and stores. Phase instructions rise from 4,121 to
4,163. Accumulation and display stay at 4,551 and 4,679. These are
offline compiler counters. They cannot establish mobile latency,
battery use or throughput.

Run from the ZeroSR integration directory with Python 3.11+ and NumPy.
Follow [Focal’s replay setup](FOCAL.md#replay) and build [Flint](FLINT.md)
first. Use fresh output paths. The first two commands need only the repository.

```sh
python3 temporal_bench/coast_results.py
python3 temporal_bench/coast_control.py
python3 temporal_bench/recurrent_coast.py "$out" --tools "$ndk/shader-tools/linux-x86_64"
LIVE_REPLAY=0 ZERO_POST_MOTION=0 REPLAY_DRIVER=0 sh "$out/temporal_bench/build_chain.sh" "$cpp" "$coast"
python3 temporal_bench/recurrent_coast.py "$separate" --recovery-only --tools "$ndk/shader-tools/linux-x86_64"
LIVE_REPLAY=0 ZERO_POST_MOTION=0 REPLAY_DRIVER=0 sh "$separate/temporal_bench/build_chain.sh" "$cpp" "$recovery"
python3 temporal_bench/coast_control.py --replay "$bank" "$worker" "$flint" "$coast" "$recovery"
python3 temporal_bench/recurrent_subpixel.py "$bank" "$worker" "$coast" "$row" --route worker --sheet 4
python3 temporal_bench/recurrent_exchange.py "$bank" "$worker" "$flint" "$coast" "$clip" --index 20
python3 temporal_bench/recurrent_spacing.py "$bank" "$worker" "$flint" "$coast" "$mid" --index 4
```

Exchange indices run from 0 through 31. Spacing uses 0 through 7.
[Recorded observations](evidence/temporal/recurrent-30/coast.json)
include the input, executable and picture identities and the per-frame
errors. Sintel © Blender Foundation, www.sintel.org, CC BY 3.0.

## Android integration

Both optional Neuron+ builds were checked against one independent
standard build with DroidDeck `cc7a51d`, ZeroFG `1e4b887` and NDK
28.2.13676358. Only five overlay headers changed. The linked Android
compositor contained each scored shader exactly once. Rebuilding the
host replay from the patched source reproduced the executable byte for
byte. All 116 native route tests passed for each trial.
Between the two matched comparison directories 18 of 20 files were
identical. Only the trial compositor and paired GPU probe changed.
Of the four scored shader modules only the quad vertex shader differed.

Both 1.5× and 2× HTP contexts on v73 and v81 matched the reference.
The compositor, its GPU probe and four Hexagon worker binaries differed.
The workers were compiled from unchanged source. Keep the exact binaries
with the build receipt for hardware tests. DSP output parity, live
presentation, sustained timing, energy use and late replies remain
unverified. No signed build or default change is part of this trial.

For a controlled follow-up the comparison directory was prepared and
rechecked with 16 shared files from the reference, including all four
workers. Each arm adds its own compositor and matching probe. This
removes the worker rebuild difference from that specific comparison.

See [native preflight](../../BUILDING.md#coast-native-check) to reproduce the build checks.
