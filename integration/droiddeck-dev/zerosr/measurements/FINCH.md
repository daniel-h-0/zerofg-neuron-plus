# Finch · learned detail and skipped pictures · 31 December 2026 UTC

**Keep Finch opt-in.** Relative to [Cove](COVE.md), it closes 25–27%
of the sharp contrast gap to Balanced going forward and 51–52% in
reverse. On each route and direction, all four errors fall against
Cove, Balanced and Lab 13 Full. Balanced still recovers more aligned
texture. The horizontal +1.25 step has a small cycle regression.
The diagnostic shader also uses more registers. A separate
[direction check](#direction-check-on-the-host) clears the horizontal
regression in host replay.

These are matched host replays under software Vulkan. GPU means
the GPU shader path. Integer uses on-time worker replies. Both have
the same display network, static input size per clip and four-phase
jitter. The results do not establish device cost or NPU latency.

## What changed

The [new head](../temporal_bench/recurrent_finch.py) adds 72 fitted
coefficients. Each of two units multiplies a projection of 24
luma features by a projection of 12 local and motion features.
The sum corrects displayed luma at gain 0.47, limited to six
8-bit levels before gating. It reuses Arc’s four registered
samples. The correction never feeds stored history. The spatial
networks and integer worker payloads stay fixed.

The vertex shader waits for a second motion observation, then
fades in the head across fast diagonals near 1.5× on supported
input sizes. It uses continuous weights on top of Cove’s area,
motion, history and local contrast weights. There is no switch
of models at an exact ratio. This protects the steeper diagonal
against a poor fit on its first arrival. An earlier fit recovered
more contrast but increased forward four-frame error. The selected
loss gives that error more weight.

## Detail and stability

The camera moves (+1.25, −0.5) output pixels per arrival or its
exact reverse. The same 192 validation patches cover both directions.
Input is 1280 × 720, output 1920 × 1080, sharpening 20%, with 20
still and 12 moving arrivals. Errors are RMS in 8-bit luma.
Contrast is the fraction of target detail in the right place.
Residual measures high-frequency error after fitting this contrast.

| Direction | Route | Method | Image ↓ | Adjacent ↓ | Cycle ↓ | Fine ↓ | Contrast ↑ | Residual ↓ |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Forward | Both | Lab 13 Full | 4.83527 | 4.75549 | 4.79503 | 4.49949 | 0.27108 | 2.51413 |
| Forward | GPU | Balanced | 4.01170 | 3.49398 | 4.46531 | 4.11837 | 0.39026 | 2.68653 |
| Forward | GPU | Cove | 3.70521 | 2.87620 | 2.77338 | 3.87205 | 0.34514 | 1.93756 |
| Forward | GPU | Finch | 3.67761 | 2.83043 | 2.75332 | 3.84006 | 0.35733 | 1.98032 |
| Forward | Integer | Balanced | 3.98495 | 3.47993 | 4.44304 | 4.10418 | 0.40130 | 2.72956 |
| Forward | Integer | Cove | 3.67582 | 2.85462 | 2.74493 | 3.83676 | 0.35520 | 1.95564 |
| Forward | Integer | Finch | 3.65144 | 2.81236 | 2.72795 | 3.80855 | 0.36683 | 1.99965 |
| Reverse | Both | Lab 13 Full | 3.67292 | 3.49971 | 3.08377 | 4.04008 | 0.32735 | 2.11293 |
| Reverse | GPU | Balanced | 3.63807 | 3.59691 | 3.64218 | 3.93640 | 0.39906 | 2.45582 |
| Reverse | GPU | Cove | 3.31723 | 2.80558 | 2.16588 | 3.69222 | 0.37326 | 1.82707 |
| Reverse | GPU | Finch | 3.26048 | 2.75285 | 2.12838 | 3.65064 | 0.38664 | 1.86222 |
| Reverse | Integer | Balanced | 3.61656 | 3.57859 | 3.64217 | 3.92014 | 0.41022 | 2.50032 |
| Reverse | Integer | Cove | 3.28942 | 2.78505 | 2.15956 | 3.65553 | 0.38407 | 1.84953 |
| Reverse | Integer | Finch | 3.23424 | 2.73449 | 2.12422 | 3.61559 | 0.39737 | 1.88552 |

The sharp gain comes with **1.92–2.26% higher residual** than
Cove. The residual remains lower than Balanced’s. Check sky,
sloped edges and gradients for grain and grid patterns. A favorable
texture score alone cannot clear them. Both averaged directions
also improve all four errors. On the reverse averaged integer
route contrast drops 0.086%.

| Sharp set | Route | Image Δ | Adjacent Δ | Cycle Δ | Fine Δ | Contrast Δ |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| 9 pans | GPU | -0.0518% | -0.1073% | -0.0346% | -0.0695% | +0.2078% |
| 9 pans | Integer | -0.0459% | -0.1001% | -0.0283% | -0.0619% | +0.1969% |
| 6 pans | GPU | -0.1996% | -0.4291% | -0.2677% | -0.2460% | +0.9161% |
| 6 pans | Integer | -0.1797% | -0.4010% | -0.2160% | -0.2218% | +0.8427% |

These are relative changes from Cove on sharp input. The same
four pooled errors also fall on averaged input. For the isolated
sharp (+1.25, 0) step the cycle error grows 0.51–0.52% despite
better adjacent, image and fine errors. At (−1.5, 0) it grows
about 0.03%. The (−1.25, 0) adjacent change is under 0.001%.
The (±1, ∓0.75) checks match Cove exactly. Use the individual
sheet views in the companion report to see these exceptions.

### Neighboring sizes

| Input | Direction | Route | Image Δ | Adjacent Δ | Cycle Δ | Fine Δ | Contrast Δ | Contrast gap to Balanced |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1248 × 702 | Forward | GPU | -0.391% | -0.502% | -0.245% | -0.329% | +1.658% | -15.012% |
| 1248 × 702 | Forward | Integer | -0.360% | -0.468% | -0.193% | -0.297% | +1.571% | -14.732% |
| 1248 × 702 | Reverse | GPU | -0.024% | -0.035% | -0.065% | -0.024% | +0.107% | -8.302% |
| 1248 × 702 | Reverse | Integer | -0.024% | -0.034% | -0.062% | -0.023% | +0.106% | -7.850% |
| 1312 × 738 | Forward | GPU | -1.940% | -1.828% | -1.228% | -1.349% | +4.504% | -10.848% |
| 1312 × 738 | Forward | Integer | -1.888% | -1.733% | -1.082% | -1.299% | +4.325% | -10.800% |
| 1312 × 738 | Reverse | GPU | -0.443% | -1.014% | -0.231% | -0.441% | +1.675% | -14.410% |
| 1312 × 738 | Reverse | Integer | -0.412% | -0.967% | -0.176% | -0.417% | +1.615% | -14.339% |

Both sizes are fixed throughout each pan. Every listed error
falls against Cove and contrast increases. Changes of size within
a sequence need separate qualification.

### Direction check on the host

[Run this comparison](../temporal_bench/finch_direction.py) to isolate
the horizontal cost. It uses one executable. The only shader change
is in the quad vertex stage. Alongside Finch’s instantaneous velocity
test, the new weight also requires transverse motion in the recent
average. It rises smoothly from zero at 0.25 to one at 0.35 output
pixels per arrival on the slower axis. Only the displayed detail
correction uses that weight.

With this change the sharp horizontal +1.25, −1.5 and −1.25 pans
match Cove exactly on both routes. This removes the cycle
regression. It also gives up Finch’s 0.78–0.81% contrast increase
on the +1.25 pan. The sharp and averaged primary diagonals still
match Finch exactly in both directions. The remaining 17
pans at 1.5× and four at neighboring sizes match Finch as well.
These comparisons check 28 pans on each of two routes.

On the original six sharp pans the direction check reduces cycle
error against Cove by 0.353% on GPU and 0.300% on integer. The
corresponding contrast gains are 0.829% and 0.759%. The nine-pan
cycle gains are 0.046% and 0.039% respectively. The averaged
results stay identical to Finch.

**Use the direction check for the next native comparison.** It
has a separate host executable. The native packages, compiler
counts, disruption suite and tables above use the original Finch.
Rerun those checks before changing the native build.

## Recovery

After three consecutive missing pictures the original projection
returns. Cove can choose that explanation even when the camera
simply accelerated. Finch keeps the clock for a coherent speed
change along the previous track. For dispersed motion it also
tests whether the displaced estimate fits two successive short
losses better than a full cycle. This decision is separate from
the display correction.

| Case | Wrong arrivals with Cove | Wrong arrivals with Finch |
| --- | --- | --- |
| Held 30 · rapid skips | 23–28 | 23, 27 |
| Advance 59 · acceleration | 20, 21, 25, 27, 30, 31 | 20, 21, 30, 31 |
| Channel 55 · acceleration | 25, 26 | None |

These are the only changed clips among 2,548. Eight wrong phases
are removed without introducing a new wrong arrival. Total errors
from onset fall from 3,893 to 3,885. Clean clips rise from 1,327
to 1,328. Both finish on the wrong phase in 241 clips. The two
acceleration fixes restore the earlier decisions on those clips.
Held 30 improves beyond the five misses of Reef. All three reduce
post-event image error. The 128 additional clips match Cove exactly.

Among 210 genuine triple skips, the total stays at 327 misses.
On their 210 acceleration partners it falls from 237 to 235.
The improvement comes from better rejection of false skips.
There is no gain in genuine triple-skip recovery on this pass.
The historical event called triple in Fresh is a cluster of
individual drops and stays outside these paired counts.

Sound and Shoal add 64 pairs on rearranged patches. These are
additional schedules on a reused bank. Each pair gives both clocks
the same apparent camera motion. The counts below require correct
phase tracking on both clocks before the event. They count success
only when both answers are correct on an arrival where the expected
phases differ. First arrival uses this same criterion at onset.

| Patches | Pairs kept | First arrival | Arrivals with distinct phases | Both correct |
| --- | ---: | ---: | ---: | ---: |
| Paired | 78 / 96 | 57 → 57 | 533 | 355 → 355 |
| Held | 78 / 96 | 46 → 46 | 533 | 335 → 336 |
| Confirm | 87 / 96 | 53 → 53 | 593 | 380 → 380 |
| Final | 78 / 96 | 56 → 56 | 527 | 360 → 360 |
| Challenge | 78 / 96 | 62 → 62 | 533 | 383 → 383 |
| Drift | 42 / 48 | 29 → 29 | 299 | 193 → 193 |
| Repeat | 42 / 48 | 30 → 30 | 299 | 193 → 193 |
| Cross | 46 / 48 | 30 → 30 | 342 | 220 → 220 |
| Advance | 44 / 48 | 24 → 24 | 312 | 155 → 155 |
| Rotate | 44 / 48 | 31 → 31 | 324 | 229 → 229 |
| Turn | 45 / 54 | 28 → 28 | 268 | 210 → 210 |
| Passage | 60 / 64 | 14 → 14 | 510 | 371 → 371 |
| Channel | 50 / 64 | 12 → 13 | 374 | 278 → 280 |
| Sound | 32 / 32 | 9 → 9 | 272 | 201 → 201 |
| Shoal | 31 / 32 | 9 → 9 | 264 | 203 → 203 |

The full clip totals retain difficult starts. Clean means no
wrong phase from onset onward. The last column measures image
error after onset. Each arrow runs from Cove to Finch.

| Test | Clips | Wrong after | Clean clips | Wrong at end | Image RMS ↓ |
| --- | ---: | ---: | ---: | ---: | ---: |
| Established disruptions | 552 | 350 → 350 | 430 → 430 | 12 → 12 | 2.59184 → 2.59184 |
| Tide rapid patterns | 32 | 50 → 50 | 16 → 16 | 2 → 2 | 2.86229 → 2.86229 |
| Swell rapid patterns | 32 | 47 → 47 | 16 → 16 | 4 → 4 | 3.09179 → 3.09179 |
| Paired · skips | 96 | 149 → 149 | 48 → 48 | 10 → 10 | 3.17188 → 3.17188 |
| Paired · acceleration | 96 | 218 → 218 | 34 → 34 | 19 → 19 | 3.44376 → 3.44376 |
| Held · skips | 96 | 201 → 197 | 38 → 38 | 11 → 11 | 3.72380 → 3.72173 |
| Held · acceleration | 96 | 234 → 234 | 32 → 32 | 22 → 22 | 3.69141 → 3.69141 |
| Confirm · skips | 96 | 157 → 157 | 51 → 51 | 8 → 8 | 2.96776 → 2.96776 |
| Confirm · acceleration | 96 | 202 → 202 | 36 → 36 | 21 → 21 | 3.48484 → 3.48484 |
| Final · skips | 96 | 158 → 158 | 47 → 47 | 10 → 10 | 3.34405 → 3.34405 |
| Final · acceleration | 96 | 213 → 213 | 36 → 36 | 22 → 22 | 3.36776 → 3.36776 |
| Challenge · skips | 96 | 105 → 105 | 58 → 58 | 2 → 2 | 3.03061 → 3.03061 |
| Challenge · acceleration | 96 | 231 → 231 | 34 → 34 | 20 → 20 | 3.61980 → 3.61980 |
| Drift · skips | 48 | 75 → 75 | 25 → 25 | 5 → 5 | 3.02893 → 3.02893 |
| Drift · acceleration | 48 | 100 → 100 | 15 → 15 | 11 → 11 | 3.11974 → 3.11974 |
| Repeat · skips | 48 | 72 → 72 | 27 → 27 | 7 → 7 | 2.97026 → 2.97026 |
| Repeat · acceleration | 48 | 106 → 106 | 16 → 16 | 8 → 8 | 3.30651 → 3.30651 |
| Cross · skips | 48 | 77 → 77 | 27 → 27 | 4 → 4 | 2.98419 → 2.98419 |
| Cross · acceleration | 48 | 81 → 81 | 18 → 18 | 1 → 1 | 3.14522 → 3.14522 |
| Advance · skips | 48 | 79 → 79 | 24 → 24 | 4 → 4 | 3.07441 → 3.07441 |
| Advance · acceleration | 48 | 157 → 155 | 13 → 13 | 17 → 17 | 3.72971 → 3.71429 |
| Rotate · skips | 48 | 56 → 56 | 26 → 26 | 1 → 1 | 3.40191 → 3.40191 |
| Rotate · acceleration | 48 | 94 → 94 | 16 → 16 | 3 → 3 | 3.56834 → 3.56834 |
| Turn · skips | 54 | 69 → 69 | 28 → 28 | 2 → 2 | 2.99675 → 2.99675 |
| Turn · acceleration | 54 | 84 → 84 | 30 → 30 | 4 → 4 | 3.43981 → 3.43981 |
| Passage · skips | 64 | 114 → 114 | 17 → 17 | 0 → 0 | 3.14860 → 3.14860 |
| Passage · acceleration | 64 | 70 → 70 | 43 → 43 | 0 → 0 | 2.83763 → 2.83763 |
| Channel · skips | 64 | 103 → 103 | 21 → 21 | 7 → 7 | 3.14978 → 3.14978 |
| Channel · acceleration | 64 | 76 → 74 | 39 → 40 | 3 → 3 | 2.82129 → 2.81506 |
| Sound · skips | 32 | 48 → 48 | 11 → 11 | 1 → 1 | 2.84606 → 2.84606 |
| Sound · acceleration | 32 | 36 → 36 | 23 → 23 | 0 → 0 | 2.65910 → 2.65910 |
| Shoal · skips | 32 | 40 → 40 | 12 → 12 | 0 → 0 | 2.84620 → 2.84620 |
| Shoal · acceleration | 32 | 41 → 41 | 20 → 20 | 0 → 0 | 2.84722 → 2.84722 |

## Reproduce

From the integration’s ZeroSR directory, use Python 3.11+ and
NumPy. The [evidence](evidence/temporal/recurrent-30/finch.json)
contains schedules, scores and hashes. Follow [Cove](COVE.md#reproduce)
for the data, worker, Cove executable and software Vulkan setup.
Choose new paths for outputs.

```sh
tools="$ndk/shader-tools/linux-x86_64"
export LIVE_REPLAY=0 ZERO_POST_MOTION=0 REPLAY_DRIVER=0
python3 temporal_bench/finch_results.py
python3 temporal_bench/recurrent_finch.py "$finch_src" --tools "$tools"
sh "$finch_src/temporal_bench/build_chain.sh" "$cpp" "$finch"
python3 temporal_bench/finch_results.py --replay "$bank" "$worker" "$cove" "$finch"
```

The replay regenerates Finch everywhere and Cove on Sound and Shoal.
The 108 small ratio cases and 36 delivery orders check input,
phase, output and history digests. It keeps the recorded scalar
errors for these cases. No game assets or bank are included.

For the separate direction check, reuse the same inputs and choose
two more output paths. The verifier checks the executable, inputs,
expected phases, output hashes and scores on both routes.

```sh
python3 temporal_bench/finch_direction.py stage "$dir_src" --tools "$tools"
sh "$dir_src/temporal_bench/build_chain.sh" "$cpp" "$dir_exe"
python3 temporal_bench/finch_direction.py replay "$bank" "$worker" "$dir_exe"
```

### Refit the network

The [fitter](../temporal_bench/finch_fit.py) uses only the pinned
Sintel training split. It ranks 2,520 tiles by high-frequency
energy and takes 768, shuffled into four sheets. The sharp and
averaged batches include both signs and a steeper transverse
step. Two repeated batches per footprint give extra weight to
the primary motion. The held observation buffer retains the
last values written at a screen location. The fit rejects luma
discrepancies above nine levels. This is a training approximation.
Only uninstrumented, quantized outputs enter the comparisons.
The motion validation split is separate. The disruption suite
uses the training bank. Of the 12 tiles in each named case, four
in Channel 55 and none in Held 30 or Advance 59 entered the fit.
Sound shares 49 of its 384 tiles with the fit. Shoal shares none.
The phase detector reads no learned display output. All three
named cases informed its tuning. Count them as regression tests.
Use `python3 temporal_bench/finch_results.py --check-training "$bank"`
to verify the tile order and overlap without running the compositor.

Install SciPy for the fit. Use the same software driver and single
BLAS thread for repeatability. Reserve roughly 2 GiB of temporary
space for each simultaneous capture. The training probe writes
local statistics and must stay separate from the native build.

```sh
export OPENBLAS_NUM_THREADS=1 OMP_NUM_THREADS=1
python3 temporal_bench/finch_fit.py stage "$probe_src" --tools "$tools"
sh "$probe_src/temporal_bench/build_chain.sh" "$cpp" "$probe"
python3 temporal_bench/finch_fit.py capture "$bank" "$worker" "$probe" "$moments"
python3 temporal_bench/finch_fit.py fit "$moments" "$weights"
```

Capture accepts an optional list of indices from 0 through 15.
Recapturing all 16 batches reproduced the moment files byte for byte
and regenerated the same 72 coefficients on this host. The fit writes
separate factors and reports whether they emit
the pinned projection. The stage and replay checks use the
checked-in weights. Sintel © Blender Foundation, www.sintel.org,
CC BY 3.0.

## Native readiness

Offline Turnip compilation for Adreno 740, excluding vertex cost,
reported no private loads or stores in the measured fragment stages.

| Stage | Registers | Maximum waves | Instructions |
| --- | ---: | ---: | ---: |
| Phase | 24 → 24 | 4 → 4 | 5,232 → 5,392 |
| Display | 24 → 24 | 4 → 4 | 4,551 → 4,671 |
| Debug display | 24 → 37 | 4 → 2 | 4,679 → 4,639 |

The native build uses DroidDeck `cc7a51d`, ZeroFG `1e4b887`
and NDK 28.2.13676358. The clean replay matched the embedded
executable. All 116 native route tests passed. Independent DSP
builds differed, so the matched packages use the same reference
payloads for both architectures. Only the compositor and GPU
probe differ. The four expected shader changes are the quad,
phase and both arbitrary-ratio fragments.

Keep the shipping defaults. Before promotion, resolve the
horizontal cycle cost, inspect noise and verify debug performance.
Measure device presentation, late worker replies, dynamic resizing,
cuts, overlays, repeated skips, sustained power and rollback.
No signing, installation or hardware measurements are part of
this result.
