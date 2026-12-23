# Paired NPU scheduling

> Measured with the older four-phase resolve. Since 21 December 2026 the default is the [accumulator](../TEMPORAL.md). What this page says about history does not describe it. The scheduling itself is unchanged.

With **NPU SR** and **Neuron+** selected, open **Frames → Processor
options → NPU frame timing**. **Normal** uses a single Vulkan submission.
**Early start** gives the upscaler a head start while retaining the
one-frame buffer. **Current frame** removes that buffer and sets a deadline
for the correction. **Parallel** keeps that deadline and submits the
remaining GPU work without waiting on the render thread for a reply.
Compare both output cadence and correction coverage
in Checks. The default is Normal. Presets reset the timing selection.

## Why check Grid coverage?

In the [Skyrim timing trial](evidence/skyrim-timing-810.json), all four
settings held four-step history (the older four-phase resolve) throughout the 30 fps comparison. Only
Normal and Early applied Grid. At 1440×810 → 1920×1080 with Neuron+ ×4,
the frame count alone hid the difference.

| Timing | Corrected / SR frames | Slots/s | Runs |
| --- | ---: | ---: | --- |
| Normal | 1,491 / 1,491 | 119.98 | A4N B4N |
| Early | 1,485 / 1,485 | 119.99 | A4E B4E |
| Current | 0 / 1,487 | 120.01 | A4C B4C |
| Parallel | 0 / 1,474 | 119.98 | A4P B4P |

The [measurement rules](SKYRIM.md#method-and-evidence) also apply to this
diagnostic build. Slots include repeats. The panel was not timed.

**Where the time went.** Nine more Parallel runs (X4) compared the stock
decoder, indirect dispatch and direct texel reads. They applied Grid on
3 of 6,617 SR frames combined. A separate trace classified 6,520 decisions.
Of 6,517 misses, 6,499 had no successful GPU input fence wait recorded by
the 6.2 ms cutoff. That includes unsuccessful waits. It does not isolate
GPU execution time. Changing the decoder alone left the bottleneck intact.

The decision trace retires entries eight frames later and drops incomplete
intervals on a history break. Its counts and the SR counters cover different
time spans. In the evidence file, decoder values 0, 1 and 2 follow the
order above. Each timing record partitions its tickets by first missed stage
or successful use. More demanding 40 fps and 60 fps requests include sparse
intervals. Compare correction rates using the SR counters.

## Which frames can use these timings?

The two stages negotiate different sizes. ZeroSR uses the scene and panel
sizes. Neuron+ uses the panel size or the fitted copy. If no Neuron+
canvas can accept the output, supported SR runs on the direct presenter.
It reads the fold after the presenter's fence. Only a successful input
submission can acknowledge a waiting producer. No midpoint is generated.

At an accepted output size, an opening or failed generation session
keeps the paired route. The base picture can display while the generator
is unavailable. A missed generation never selects GPU motion estimation.

In the original Zero 04 test build, Current frame and Parallel worked only
on fixed 540p and 720p inputs to 1080p. The updated worker path also accepts
[continuous features](HTP.md#continuous-grid-lite-on-thor). Parallel uses
two upload slots of eight bytes per input pixel each, plus draw commands.
At 1440×810 the feature storage totals 17.8 MiB. The deadline limits which
reply may contribute detail. An in-flight copy can still delay the frame.

## Dependencies

On source N, the GPU packs the new input's luma into the layout expected
by [ZeroSR on HTP](HTP.md). The two buffered modes resolve source N−1
with that source's correction, then copy the image for Neuron+.

- **Normal** uses one fence after all of this work.
- **Early start** (`early_fold=1`) adds a fence after packing. HTP can read N while the GPU works
  on N−1. Neuron+ waits for the full image and the end of the HTP lease.
  Both command buffers stay on one queue. Neither the source delay nor
  the two-job limit changes.
- **Current frame** (`early_fold=1`, `same_source=1`) resolves N. The
  presenter submits the packed input, allows motion and camera work to run
  while HTP processes that source, and waits for its exact ticket. The
  fence and worker share a 6.2 ms deadline starting at the input fold.
  A missed split, stale ticket or late reply leaves the base image intact.
  Switching source age invalidates the old pair. An outstanding worker
  keeps its input until it has stopped reading it.
- **Parallel** adds `async_source=1` to Current frame. A separate thread
  waits for the input and the matching HTP result. It signals a Vulkan
  timeline semaphore to select the corrected or base draw on the GPU.
  Two mapped buffers hold the draw commands and corrections. A buffer
  stays reserved until the GPU retires its last reader. The observer
  can reject a late RPC without waiting for it, but must finish a copy
  that has already started. This shifts the wait off the presenter.
  The GPU still needs the decision before it can resolve the image.
  A device without an enabled timeline feature uses Current frame.
  A busy buffer on an active timeline skips that correction. Neither
  case changes the frame generator.

In Checks, **Current source** counts unbuffered resolves. **Early start**
counts successful splits. **Parallel** counts actual semaphore waits
attached to those submissions. **Correction applied** counts frames
that received the neural detail. A timeline count can include misses.
For a replay that requires the parallel path, pass `-EarlyFold
-SameSource -AsyncSource`. Each switch depends on the preceding one.

A job retains its own fences across setting changes. A busy flight or
unavailable second command buffer keeps the single submission. If Neuron+
declines after recording, the presenter submits both buffers together
for the real frame. A rejected second submission forces queue settlement.
Unknown completion stops reuse. A failed wait suppresses generation.
The first accepted split per activation logs `ZeroSR early_fold active`.

## Current-frame replay

On Thor with DD-Turnip 1.7.0, the same binary ran both orders on 128
consecutive F1 inputs per case. After 32 warm-ups, each mode used 184 of
184 corrections per row. The two retained images at source 15 matched in
every comparison. The jitter fixture adds phase metadata to video and
exercises the history path. It cannot measure jitter reconstruction quality.

| Input | Early start, median readback (ms) | Current frame, median readback (ms) |
|---|---:|---:|
| 720p spatial | 19.15 / 19.18 | 22.10 / 22.21 |
| 720p jitter | 19.79 / 19.92 | 22.43 / 22.61 |
| 540p spatial | 18.97 / 19.07 | 21.43 / 21.40 |
| 540p jitter | 19.54 / 19.65 | 21.49 / 21.55 |

Each cell lists the two runs. Readback starts when the current input
enters the offscreen replay and ends when both images reach host memory.
It includes a second queued input. Early start reads out the **previous**
source. Current frame removes one source interval from that dependency
but adds work before submission. Input-to-display latency requires a
separate measurement.

On a repeating 32-input 720p sequence the current-frame path missed
three of 96 corrections, one after each wrap. Early start missed none.
All 12 retained real frames and 12 midpoints agreed between runs.
The [receipts](evidence/turnip/current.json) include run-level times,
source and image digests, and the misses. In the workspace, run
`python tests/native/current_test.py` from the `zerosr` folder to audit them.
The paired replay takes `-EarlyFold` for the control and adds
`-SameSource` for the trial. In the app, Checks counts early submissions,
current-source draws and corrections separately.

## Parallel replay

The same Thor ran **Current frame** and **Parallel** in both orders
on DD-Turnip 1.7.0. Each run used 128 consecutive F1 inputs and a
two-deep queue. The table gives the median input-to-readback time for
each of two runs, in milliseconds. Both modes resolve the same source.

| Input | Current frame | Parallel |
|---|---:|---:|
| 720p spatial | 22.14 / 22.35 | 21.97 / 21.86 |
| 720p jitter | 22.50 / 22.58 | 22.24 / 22.37 |
| 540p spatial | 21.24 / 21.18 | 21.66 / 21.42 |
| 540p jitter | 21.55 / 21.54 | 21.78 / 21.81 |

Parallel reduced the mean of the two medians by 0.33 ms for 720p
spatial and 0.23 ms for 720p jitter. It added 0.34 and 0.25 ms at
540p. Leave the timing choice manual. These measurements include
the output copy, and a game can queue work differently.

All 1,472 measured pairs used their own correction. Across the eight
Parallel runs the timeline handled 988 submissions, including warm-up.
Of those, 17 used the base draw, all outside the measured windows.
The sampled real frame and midpoint at index 15 matched across modes
within each input and phase case. Only those images were retained.

The [measurements](evidence/turnip/parallel.json) include the timeline
counters, image digests, driver and per-run p95. Run
`python tests/native/current_test.py` from the `zerosr` folder to check the
archive, or append `--parallel DIRECTORY` to compare the raw runs in
recording order. The control uses `-EarlyFold -SameSource`. The trial
adds `-AsyncSource`.

## Thor replay

[Saved measurements](evidence/turnip/scheduling.json) cover Adreno 740,
Hexagon v73, DD-Turnip 1.7.0, the [symmetric contexts](HTP.md), mode 70,
four workers and one midpoint per 60 Hz input. Output was 1920×1080.
The jitter fixture adds phase metadata to ordinary F1 video. It tests
processing time without establishing quality on jittered game input.

Each cell compares single → early in milliseconds. **Ready** estimates
when generation finished in the instrumented prototype. **Readback**
measures when the offscreen images were available on the host in the
integrated replay. These are separate experiments.

| Input | Ready median | Ready p95 | Readback median | Readback p95 |
|---|---:|---:|---:|---:|
| 720p spatial | 13.38 → 12.80 | 14.19 → 13.54 | 19.14 → 19.23 | 20.54 → 19.93 |
| 720p jitter | 14.25 → 13.19 | 15.41 → 13.99 | 19.80 → 20.00 | 20.52 → 20.82 |
| 540p spatial | 12.82 → 12.33 | 13.78 → 13.44 | 18.99 → 19.10 | 20.06 → 19.79 |
| 540p jitter | 13.78 → 12.70 | 14.73 → 13.42 | 19.55 → 19.80 | 20.61 → 20.49 |

**Ready** sums recording through input submission, queue dispatch, the
first fence wait, SR, any remaining full-fence wait and HVX generation
on each pair. It omits the short submit-to-enqueue gap and output work.
Two 128-source runs per cell and setting each discarded 32 warm-ups.
All 1,536 measured pairs used matching corrections. Five estimates exceeded
16.67 ms with single, zero with early.

**Readback** spans recording through output copy and fence completion.
The two-deep replay normally queues the next paced source before collecting
the previous output. Its worker column includes that scheduling delay.
The archive also reports recording time and the interval between successive
readbacks. All p95 values use nearest rank. Earlier generation increased
the available time before the next source, while median readback rose
0.09–0.24 ms. Game presentation and 120 Hz scanout require separate tests.

## Checks

The integrated replay used one binary on DD `8283f43`, before adding
the one-shot activation log. Each height used the same 32 inputs, with
32 warm-ups and 96 measured frames per case. The controls ran
`npu60,npu60j,srnpu60`. The trial ran `npu60,npu60j` with `-EarlyFold`.
Each trial case reported 128 split submissions including warm-up. All
controls reported zero. All 768 paired and 192 standalone measurements
used the matching correction, with zero queue drains. The jitter logs
counted three skips including warm-up. The eight retained paired images
at sample 15 matched across settings. Both standalone samples matched
the corresponding spatial real frames.

An isolated Linux test exercised the patched presenter routines from
`c83d4bc` and `8283f43` on lavapipe with synchronization validation.
Each pin passed 256 frames with policy changes, 19 blocked resolves,
48 real-frame fallback batches including 22 split batches, 24 aborts
and injected settlement and quarantine paths. No Android presentation
surface or DSP was involved in these checks.

In the source workspace, run `python tests/native/scheduling_test.py` from
the `zerosr` folder to check the archive. With the original local receipts, append
`--replay DIRECTORY --traces SINGLE_DIRECTORY EARLY_DIRECTORY` to rebuild
and compare both measurement sections. Fresh timing results will differ.
The workspace file `tests/native/README.md` describes the live-change and
fault-injection tests.
