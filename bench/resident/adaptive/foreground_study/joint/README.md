# Joint Zero reconstruction and interpolation test

This is an offline analysis of decoded RGBA8 pictures. Only the observed frame sequence and phase
labels reach Zero. Only its reconstructed endpoints reach the interpolator. The counterfactual ideal
arm substitutes the corresponding high-sample real images. Both are judged on independently rendered
missing times. No engine metadata, target masks, target images, depth or flow are arguments to a
frame generator. This does not measure gameplay, pacing, presentation or rendered-device SR.

## Build and run

Use a private scratch directory with several GiB free and set `TMPDIR` there. The host
comparators are serial. `J` below is this directory, `Z` is `integration/droiddeck-dev/zerosr`, `A` and `B` are
the earlier and current `resident/adaptive` directories, and `S` is scratch. Render with the same
C++ compiler, generated texture set and EGL driver used for the normal real sequence. The
temporal_bench scene builder consumes pseudorandom values in C++ expressions whose evaluation order
differs by compiler. The default renderer compiler is `g++`. Select a different one via `RENDER_CXX`
only with a matching reference. The output renderer must support `witness=1`, `coverage.r8` and
`hud=blink` as in `53e29d8c`. Earlier copies without true masks deliberately fail.

```bash
sh "$J/build.sh" "$A" "$S/old"
sh "$J/build.sh" "$B" "$S/new"
python3 -B "$J/test_joint.py"
python3 -B "$J/test_witness.py"
python3 -B "$J/render.py" "$Z/temporal_bench/render.cpp" "$tex" "$S/fixture" \
  --scene forest_walk --seed 19443 --size 848x480 --height 720 --rate 2 --fps 60 \
  --reference "$pair_input"
python3 -B "$J/reconstruct.py" "$S/fixture" "$chain" "$S/control"
python3 -B "$J/score.py" "$S/fixture" "$S/observed" "$S/old/neuron" "$S/new/neuron" \
  --endpoints "$S/control"
python3 -B "$J/score.py" "$S/fixture" "$S/ideal" "$S/old/neuron" "$S/new/neuron"
python3 -B "$J/summarize.py" "$S/observed" "$S/ideal" --zone
```

`$pair_input` is the independent `suite/pair_input.py` pack with `in_NN.rgba` and `labels.txt`.
Alternatively use `--direct RENDERER` to check both full streams against a second real render. Any
mismatch rejects the fixture. `$chain` is a `temporal_bench/build_chain.sh` replay. The chain runs
`grid=any sharp=0` in an isolated writable working directory. Jittered runs require the correct
phase rotation after warm-up. `--pattern off` and `--sharp .2` exercise corresponding unassisted and
sharpened controls. Use a second reconstruction and pass `--alternate OTHER_DIR` to compare endpoint
algorithms with the *same* generator on both sides. To substitute GPU workers, point `score.py` at
host executables with the same argument order as `driver.py`, namely `INPUT OUTPUT HEIGHT FRAMES
FACTOR`. The output file must contain consecutive pair-major phases 1 to factor minus 1 for all
pairs, omitting originals. Each driver sees the entire chronological input, including warm-up.
Driver and optional adjacent `PRODUCTS.sha256` identities, endpoint digests, output digests and
per-image CRCs are recorded.

## Timing and interpretation

The default source contains 24 endpoints and 14 unscored warm-ups. A rate of 2, 3 or 4 renders
exactly the required subframe references. Rate 12 shares a single real cadence between all three
multipliers. The oracle keeps the camera, actor and wind in seconds and counts jitter, HP and blink
at the real cadence. It advances no hidden history between missing frames. Each target includes its
own linear coverage of the actual HUD draw and an independent center-sample object ID. Keep each
seed and cadence separate. The 10 real rows repeat for each multiplier. Count them once per distinct
renderer input when aggregating.

- `targets.csv` contains unnormalized RGB absolute and square sums. Divide each by three times
  `pixels`. `severe` means at least one RGB channel differs by 64 levels or more. `fixed` and
  `added` are direct, paired counts, so their difference must equal the severe-count change. Alpha
  does not enter these scores.
- `scaled_residual` is the absolute deviation of signed generated error from the time-weighted
  endpoint errors at the same screen position, accumulated in integer units. Divide by
  `3*pixels*gap` for generated frames. It measures screen-space error. It cannot recover object
  motion. The ideal arm therefore has residual equal to MAE.
- `best_tile` and `worst_tile` are signed extrema of local MAE change on 32×32 tiles clipped at the
  bottom, requiring at least 64 scored pixels of that zone. Zero means there is no opposite-signed
  change above that support threshold. `x,y` locate the worst loss.
- `hud` is positive coverage, `halo` its one-pixel external ring. `held`, `actor`, `wire` and
  `foliage` use center IDs outside HUD coverage. `exposed` means a screen location covered by the
  HUD, actor or held object at either endpoint, but by none at the target. This is a screen-level
  proxy. The ring, object classes and exposure may overlap. Empty zones are omitted.
- On generated targets, `hud_both`, `hud_one` and `hud_none` partition `hud` according
  to how many real endpoints have positive HUD coverage **at that screen position**.
  This separates persistent lettering from a disappearing prompt or a moving edge.
  The scorer checks the sums of every additive measure. `vacated_hud` counts
  positions now free of HUD coverage that had it at either endpoint. This can
  overlap both the ring and other classes. The input masks never reach the worker.

## Direction and correction controls

`reconstruct.py` rounds the source period to integer milliseconds for `chain_replay` and requires a
complete Grid dispatch or matched response count. It records the lock count, flags, source, executable,
trace and RGBA hashes. During the scored interval the lock counter must advance once per jittered
frame. Centered inputs must never lock. This is an offscreen Grid count. It does not demonstrate
successful correction coverage by an asynchronous device worker.

Pass `--reverse` to `score.py` to reverse the input sequence of both frame generators. Keep the
reconstruction causal and index the targets, CRCs and output rows in forward time. The first phase
of the reversed pair corresponds to the last chronological phase of the original pair. The output
stream SHA records the native order emitted by each generator. The direction check reuses the original
scenes. A generator with history starts fresh at the opposite end.

## Isolating endpoint and planning changes

To compare two reconstructed endpoint sequences, use the same foreground
worker for both. The ordinary comparison supplies independent output hashes.

```bash
python3 -B "$J/score.py" "$S/fixture" "$S/ordinary" "$S/new/neuron" "$S/new/neuron" \
  --endpoints "$S/a" --alternate "$S/b"
python3 -B "$J/repaint.py" "$S/fixture" "$S/crossed" "$B" "$S/a" "$S/b"
python3 -B "$J/effects.py" "$S/crossed" --reference "$S/ordinary" --zone all hud halo exposed
python3 -B "$J/test_repaint.py"
```

Each side estimates motion and renders the ordinary mode 70 pair first.
The probe then redraws the same plans into a separate buffer with the
other sequence's colors. Source and output counts are checked. Only the
scorer reads the withheld pictures. Use one compiler and matching floating
point options, as in `build.sh`. Leave temporary space for four generated
streams per factor. The example above runs forward only.

* In the four measurements `00`, `01`, `10` and `11`, the first digit
  identifies the source of the plans and the second identifies the colors.
  The ordinary pair is `00` and `11`. Scores in `render_before.csv` and
  `render_after.csv` hold the first and second plans respectively.
* For a measured error E the planning contribution is
  `((E10 - E00) + (E11 - E01))/2`. The rendering contribution is
  `((E01 - E00) + (E11 - E10))/2`. The sum is the observed error change
  before display rounding. A severe contribution can be a half event.
  Positive numbers mean more error.
* Planning includes motion, cuts, overlay and foreground decisions made
  before drawing. Rendering includes the actual colors, visibility and
  other pixel tests evaluated while drawing. Any interaction is split
  evenly. These figures cannot attribute all planning changes to motion
  vectors or all rendering changes to a model's color reconstruction.
* `plan-*.csv` records eligibility for each endpoint pair. `info.json`
  binds the inputs, builds, four output streams and measurement files.
  The optional `--reference` requires both ordinary outputs to match
  `score.py` on identical endpoints for every tested factor.

### Two matched 720p diagnostics

On two 24-frame, jitter-assisted streams, the pre-model chain
(`397fcd9d981f6353`) and one motion experiment (`34dc1104732e29e1`)
both completed 24 corrections. At ×3 each stream supplies ten scored
endpoints and eighteen generated targets. Sharpening was off. The numbers
below are generated-frame differences in motion experiment minus pre-model
order. These SHA-256 prefixes identify host diagnostic binaries.

| Scene | MAE before → after | Plan | Render | Severe before → after | Plan | Render |
|---|---:|---:|---:|---:|---:|---:|
| Forest | 4.575814 → 4.601708 | +0.000524 | +0.025371 | 123,024 → 115,015 | +61 | −8,070 |
| Town with blinking HUD | 2.544061 → 2.665054 | +0.005084 | +0.115909 | 56,578 → 57,792 | +2,280 | −1,066 |

In the town sequence most MAE growth came from drawing the new colors.
The extra severe events came from the plans. On the HUD pixels alone,
MAE improved from 17.767085 to 17.638577. Keep the separate masks and
the actual generated phases in any promotion decision. This small probe
does not establish behavior in other scenes.

### Matched post-motion switch, December 27 UTC

These comparisons isolate the early post-motion switch on the same host
reconstruction route. The SHA-256 prefixes are `a5a05512aa934b8f` (off)
and `44937ec6b9e92717` (on). The same four crossed sequences, including
the ordinary outputs, matched between `e6967426` and `05363898` at every
setting. Each observation stream had 24 corrections. Use `forest_walk`
seed 19443 with a fixed HUD or `town_turn` seed 571243 with `hud=blink`.
Source sizes were 848×480 for 720 and 1280×720 for 1080. The town oracle
used `--rate 12`. The forest oracle used 120 divided by input cadence.
All but the centered control used the RGSS pattern.

Each row summarizes generated images only. MAE is in 8-bit RGB levels.
The two signed columns split the MAE change using both endpoint orders.
An original endpoint appears in the comparisons at each compatible
factor. Avoid counting it more than once when pooling results.

| Scene | Height | Input Hz | Gap | Generated MAE off → on | Plan | Render | Severe off → on |
|---|---:|---:|---:|---:|---:|---:|---:|
| Forest, centered | 720 | 60 | ×2 | 4.299970 → 4.299970 | 0 | 0 | 50,332 → 50,332 |
| Forest | 720 | 60 | ×2 | 4.194751 → 4.257710 | −0.019933 | +0.082892 | 44,411 → 39,580 |
| Forest | 720 | 40 | ×3 | 4.564203 → 4.609712 | −0.005059 | +0.050567 | 124,287 → 113,432 |
| Forest | 720 | 30 | ×2 | 4.793315 → 4.820453 | −0.026928 | +0.054067 | 72,422 → 67,372 |
| Forest | 720 | 30 | ×4 | 4.749179 → 4.776754 | −0.024963 | +0.052538 | 215,080 → 197,910 |
| Forest | 1080 | 40 | ×3 | 4.828045 → 4.857123 | −0.019015 | +0.048092 | 355,560 → 326,912 |
| Town | 720 | 40 | ×2 | 2.557191 → 2.716479 | −0.006030 | +0.165317 | 27,944 → 27,429 |
| Town | 720 | 40 | ×3 | 2.541447 → 2.685530 | −0.010046 | +0.154129 | 56,837 → 55,047 |
| Town | 720 | 40 | ×4 | 2.556222 → 2.709087 | −0.005983 | +0.158847 | 86,505 → 84,428 |

The switch reduced severe events and RMS error in the jittered forest
sequences. All 54 generated town images lost MAE. At ×3 in town,
endpoint MAE rose from 1.996794 to 2.085367, generated RMS from 7.2441
to 7.2991 and temporal residual from 3.240856 to 3.386433. The dominant
effect was in the supplied colors. A local error can have another cause.

For example, at half time after source 22 the 32×32 tile at (256,544)
yielded 11.0417, 11.2220, 39.9632 and 39.7327 in crossed order. The
plan contributed +28.7161 and the colors −0.0251. A marginal local
translation won over the camera on downsampled luma. The
[RGB holdout](../README.md#checking-a-local-motion-against-the-camera)
targets this decision. It runs at draw time, so its own endpoint reads
belong to the render term in future crossed runs.

## Private shell witness

Use `../device/build.sh` to build a mode 70 comparator with its matching worker pairs and host logs.
Choose a small, declared set of scored pairs. The reference and candidate arm must have consumed the
same reconstructed endpoints. Build a separate crossed comparison for a second SR candidate to
isolate each change. The selected source cadence, endpoints and requested phase count are the only
case data in the device input. Keep the resulting kit and manifests private.

```bash
python3 -B "$J/witness.py" stage "$S/device" "$S/short" \
  --pair "$S/observed" "$S/control" 2 15 \
  --pair "$S/reverse" "$S/control" 2 15
python3 -B "$J/witness.py" check --host "$S/short/expected.json" "$S/short/host/"*.log
```

`$S/reverse` is the same invocation as `$S/observed` with `--reverse`. The stager validates the
existing kit sums, pins the exact workers, then demands agreement between the compact host owner
simulation and every selected scored image CRC. The host comparison sends only the selected
pairs, in the order listed. Any divergent phase fails staging. Before treating
a rejection as a motion-history effect, compare the two host builds with the same compiler,
instruction target and floating-point contraction flags. Tiny input-dependent rounding changes
can also alter a phase CRC. The command prints the digest of
`kit/SHA256SUMS` to bind the transferred files. No connection or transfer is made by this script.

After the device owner has acquired exclusive access and verified the staged checksums, the command
inside that private directory is `sh run.sh HEIGHT ARM 7 1 sequence` for each selected resolution and
both `prior` and `candidate`. Save each output and check them together with
`python3 -B "$J/witness.py" check "$S/short/expected.json" LOG...`. This checks the requested ordered images,
agreement with the host edit decisions, and shell timings. It cannot verify display presentation.

Add `--progressive` to both staging and checking, and use `sequence-progressive`
as the last argument to `run.sh`, to exercise first release on the same pairs.
The ordinary pass records all phases. A second owner session repeats each
multi-output request with progressive delivery. On its first request for
each pair the callback reads the released image, then overwrites it with
poison. The tail must leave the poison intact. The client also compares
all phases and the edit decision between passes. The checker requires
matching phase CRCs, cumulative worker stamps through the ordinary flush,
and one first-release and final time per timed progressive request. It
keeps both times separate. It never interprets the tail's stamps as the
duration of the whole request.

This experiment explicitly requests a clocked sequence with default cache
allocation. The Android compositor uses ordinary delivery and selects its
cache profile separately. The two kinds of evidence answer different
questions.

## Consecutive requests with the Android inline client

The development compositor uses `zfn_open_cached` and `zfn_generate`.
When HTP shares the device it selects `ZFN_CACHE_PAIR`, borrowing the
worker cache for each timed RPC. Otherwise it uses `ZFN_CACHE_DEFAULT`.
Neither route negotiates progressive delivery. To check these paths
against two prepared engine exports and their packaged worker trees,
use the separate [app client](../device/replay.cpp).

```bash
python3 -B "$J/app_witness.py" stage "$S/app" --arch v73 \
    --prior "$OLD/engine" "$OLD/workers" --candidate "$NEW/engine" "$NEW/workers" \
    --stream "$S/source30" "$S/endpoint30" 4 14 9 \
    --stream "$S/source40" "$S/endpoint40" 3 14 9
```

Use the output of `render.py` for each source and `reconstruct.py` for
its endpoints. Each stream names a phase multiplier, first real image
and number of consecutive pairs. Up to twelve streams and twelve pairs
per stream fit the bounded replay. Only the reconstructed RGBA inputs,
source cadence and requested counts enter the fixture. Cadence labels
set the comparison budget. They do not enable the clocked API.

For a matched visibility control, `--layer` accepts the same five
arguments followed by a [layer name and variant](#visibility-controls-on-moving-scenes).
The additional layer is composited on the reconstructed real pictures.
Its clock starts at the fixture's first scored real, so selecting a
later interval preserves the original motion and the timing of edits.
Use `held 0` to repeat only the first picture for the entire interval.
Combine `--layer` and `--stream` arguments in presentation order. The
packed file contains the resulting endpoint pixels, timing and counts.
Neither output labels nor withheld targets enter the device sequence.

The stage command requires the Linux Android NDK in `ANDROID_NDK_HOME`,
the engine's `bench/resident` tree and the layout emitted by
`build_workers.sh`. It checks source hashes, recompiles the two inline
clients with timing, requires identical Android probes, runs the
projection arithmetic guard and computes each arm's unclocked host
checksums. It prints the SHA-256 digests of both the kit manifest and
the private `expected.json`. Record both values. The kit includes
`expected.json.sha256`, so the manifest also covers the host reference.
Keep the kit and source data private. Verify the resulting manifest
before and after any transfer. The script has no device access.

Under the device owner's normal exclusive-access and fault checks, run
`sh run.sh HEIGHT ARM 11 1 sequence` in the private kit for each height
and both arms. This probe runs both cache profiles serially. It starts a
new sequence per stream and repetition, rotates the three input slots,
preserves the previous image and identity, and alternates output banks.
The readback pass checks the returned phases, both input images and
timing identities. The subsequent warm passes time only calls to the
inline generator. A rejected call aborts the probe.

```bash
python3 -B "$J/app_witness.py" check "$S/app/expected.json" LOG... \
    --samples 11 --csv "$S/app/timing.csv" --pairs "$S/app/pairs.csv" \
    --expected-sha256 "$EXPECTED_SHA256"
```

Use the recorded digest for `EXPECTED_SHA256`. The checker also verifies
the sibling `kit/expected.json.sha256` when available. Older kits and
copied reference files can use the explicit digest alone.

The checker requires all frames and edit decisions in each profile,
the requested sample count, consistent wrapper, round trip and owner
durations, and six DSP durations summing to the reported final stamp.
The maximum and nearest-rank p95 pool calls at a given source cadence,
height, factor, arm and cache profile. The slowest median groups by
individual pair first. These figures exclude SR, graphics transfers,
display scheduling and the consumer's handoff work.

The optional pairs table keeps each clip, start, cache profile and input
period separate. It counts differing output phases and lists both edit
decisions. Call and stage times are medians of the repeats. Deltas
subtract prior from candidate. Worker stages use the 19.2 MHz timer.
Their medians need not sum to the call median. The peak and the number
of calls longer than one input period expose slow outliers, including
first pairs after a reset. The comparison period at 120 Hz output is
16.67 ms for ×2, 25 ms for ×3 and 33.33 ms for ×4. Remaining inside
the period alone cannot establish timely delivery to the display.

Use `check --reserve-ms 2` to ask how often generation would leave
less than 2 ms for other work. The report and optional pairs table keep
the original period and overrun count alongside the shorter budget
and its count. A call ending exactly at the budget fits. The reserve
must be nonnegative and shorter than every input period. A zero reserve
preserves the original table columns. The selected reserve is a
sensitivity check. Measure actual handoff and upscaling in the app.

## Estimating delay across consecutive pairs

A short call can still finish late if the preceding one used too much
of its interval. Replay the same verified logs under a serial schedule
that accepts every input at the recorded cadence, without skipping.

```sh
python3 -B "$J/serial_cost.py" "$S/app/expected.json" LOG... \
    --samples 11 --reserve-ms 2 --calls "$S/app/serial.csv" \
    --summary "$S/app/serial-summary.csv" --expected-sha256 "$EXPECTED_SHA256"
```

The checker runs the same CRC, edit, timestamp and repetition tests as
`app_witness.py check`. It orders pairs by their numeric packet indices.
Only continued pairs from the same clip inherit delay. Every restart,
new repetition, worker or cache profile begins with an empty queue.
For each call add the inherited wait, the measured call duration and
any simulated additional work. Carry the excess over one input interval
into the next continued pair. The optional reserve adds a second model
alongside the original one. The recorded input rate sets the deadline
even when the factor would produce more than 120 frames per second.

`call_over` counts calls exceeding their interval in isolation.
`serial_over` includes the inherited wait. `waited` counts successors
that started late, including any that recovered before their deadline.
The model keeps fractional nanoseconds through the comparisons and
rounds only when reporting. A positive sub-nanosecond delay can appear
as zero in milliseconds. The summary reports nearest-rank percentiles
by height, cadence, factor, worker, cache and reserve.

`outside_owner_ms` is elapsed client time outside the owner interval.
`owner_unstamped_ms` subtracts the six DSP stages from the owner interval
on each call. This residual can include transport, scheduling and local
memory acquisition or release. The timers alone cannot attribute it
to a particular cause. These records model a serial stream. They do
not measure the app's queue, display timing or the cost of reconstruction.

## Visibility controls on moving scenes

Use `occluder.py` with NumPy for a moving surface whose exact trajectory
and screen-relative edits are under test control. The source fixture
supplies background truth at each missing time. The inserted layer is
composited after reconstruction, independently into each observed endpoint
and target. This isolates the interpolator's response. It cannot establish
how an upscaler would reconstruct the inserted detail.

```bash
python3 -B "$J/occluder.py" "$S/fixture" "$S/colors" "$S/cross" \
    --kind cross --variant 0 --gap 4
CXX="$J/../device/reference.sh" python3 -B "$J/../run.py" "$A" \
    "$S/cross/manifest.json" "$S/cross.csv" --candidate "$B" --gap 4 \
    --tiles "$S/cross-tiles.csv"
```

Pass the same gap to both commands. The generated stream alternates
reconstructed reals and that gap's withheld targets. The scorer reads
only reals as input when the gaps match. The first scored real is time
zero. Use a fixture with at least six scored reals to cover the edits.
Choose variant 0 or 1 to change the approach direction.

* `slats` moves thin bars under a fixed opaque and translucent graphic.
  `blind` removes this graphic after the fourth input interval.
* `glass` moves a 15/16 opaque surface. `faint` uses low-contrast detail
  at 13/16 opacity. Both have their own horizontal and vertical travel.
* `cross` moves a third-width silhouette by 47 pixels per input
  interval. `cut` removes a smaller object after the fourth interval.

The label file describes this test layer. Labels 0 and 1 mark unmodified
background and open slat gaps, 2 marks a bar, 3 and 4 mark glass and
faint detail, 5 marks the opaque moving shape and 6 marks the screen
graphic. On held-out frames, 7 replaces 0 or 1 when at least one
neighboring real contains the inserted moving surface there. The
region scores do not derive from the worker's masks.


## Sixty-input replay with visibility controls

For a 60 → 120 Hz test, prepare the following two 24-frame fixtures at
each height. Use `--rate 2 --fps 60`, the four-phase rotated grid and
a 64-sample reference. The inputs were 848×480 for 720p and 1280×720
for 1080p. The forest uses scene `forest_walk`, seed 19443 and fixed
graphics. The town uses `town_turn`, seed 571243 and blinking graphics.
All four reconstructions used Grid Any, sharpness zero, 17 ms and
the same replay executable, SHA-256
`ced70b327851e919dd9dd6f005d950e83973720f5bc008946348c97e014972d6`.
Each reported 24 corrections and 17 locks with the expected phase order.

With `F` and `T` pointing to those source fixtures and `FC` and `TC` to
their reconstructed endpoints, create a separate kit for each height.

```bash
python3 -B "$J/app_witness.py" stage "$S/app-60-$height" --arch v73 \
--prior "$OLD/engine" "$OLD/workers" --candidate "$NEW/engine" "$NEW/workers" \
--stream "$F" "$FC" 2 14 9 \
--stream "$T" "$TC" 2 14 9 \
--layer "$T" "$TC" 2 17 3 slats 0 \
--layer "$T" "$TC" 2 17 3 blind 1 \
--layer "$T" "$TC" 2 17 3 glass 0 \
--layer "$T" "$TC" 2 17 3 faint 1 \
--layer "$T" "$TC" 2 17 3 cross 0 \
--layer "$T" "$TC" 2 17 3 cut 1 \
--layer "$F" "$FC" 2 17 3 slats 1 \
--layer "$T" "$TC" 2 20 2 held 0
```

The reconstructed streams, layers and held pairs reproduced both
original private sequence files byte for byte.

| Height | Sequence SHA-256 |
|---|---|
| 720 | `0d24bdfe106436e0b58ad30a7b3f739fba2120f3b66187478e7bc23fe0429e8b` |
| 1080 | `6dbc0f4370132db6521aa9877552673eeda6bd3d0267f3a23e6a9d7da545cb38` |

The score for each ordinary midpoint uses the corresponding withheld
render. For the inserted layers, apply the same composition at the
withheld instant. The held target is the original repeated image.
All 164 host phase checksums from the two app arms matched the scored
sequences. The baseline is standard mode 70. The opt-in worker contains
the foreground changes through `03e7f23d`. Both consume the same
reconstructed endpoints. A loss means a higher RGB error sum or a
larger number of severe pixels on that target.

| Height | Inputs | Targets | RGB MAE, standard → trial | Severe pixels fixed / added | Losses |
|---|---|---:|---:|---:|---:|
| 720 | Forest and town | 18 | 3.58987 → 3.58739 | 385 / 57 | 3 |
| 720 | Slats and blind | 9 | 10.58856 → 7.32853 | 244,348 / 12 | 0 |
| 720 | Glass, faint, crossing and cut | 12 | 3.68290 → 3.68294 | 44 / 22 | 3 |
| 1080 | Forest and town | 18 | 3.40811 → 3.40612 | 932 / 118 | 2 |
| 1080 | Slats and blind | 9 | 10.71855 → 7.15092 | 591,578 / 37 | 0 |
| 1080 | Glass, faint, crossing and cut | 12 | 3.39478 → 3.39402 | 423 / 147 | 4 |

All four held cases stayed exact. RGB error decreased on 46 of 82
midpoints and increased on 10. Twelve lost by either measure.
Removing the 18 opaque-bar tests leaves a net 1,440 fewer severe
pixels. Within 1080p town, the most costly local changes were +1.440
levels in a 32×32 tile under glass and +1.201 on a plain frame.
Both were already present when comparing standard mode 70 with
`32ece585`. Comparing `32ece585` with `03e7f23d` directly leaves two
individual losses and 836,845 fewer severe pixels. The artwork tests
reuse the same camera sequences. These results show sensitivity to
specific visibility cases and do not estimate the prevalence of such
cases in games.
