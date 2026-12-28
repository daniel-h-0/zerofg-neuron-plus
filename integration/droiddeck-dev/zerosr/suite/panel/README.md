# Transaction-level observations on Android

The private comparison build connects each SR observation to the pictures which
reach Android's SurfaceControl transaction API. Production builds have no probe,
recording path, new permission or UI setting. The host replay, UI counters and
SurfaceFlinger rings alone cannot make this association.

## Build and capture

Use a disposable checkout of the DroidDeck 5e3228a Android export. Use a separate
test carrier ending in `.review` and the isolated `zero-lab-review/` data directory.
The installer, carrier, runtime lookup, directory constants and export hashes must
agree before instrumentation. Never change the owner's package, carrier or profiles
to match a test. With that isolated input, run

```sh
python3 instrument.py "$private/integration/droiddeck-dev" "$base/pinned.tar"
```

For a **target exchange comparison**, add `--exchange-ready` to that command.
The isolated settings writer then reserves compatible images when a Neuron+
session opens. The first accepted real frame must show mode 2, compatible
storage and no exchange. Switching a running ordinary session into this
control can be too late for allocation. After warm-up compare `ready`, `1`,
`1`, `ready` with the same source, blit policy and render size. A focus
change reapplies the control. Check the measured mode on every window.
This option leaves other generators, published builds and profiles alone.

The script verifies the export and pinned archive, reconstructs the Android patch
and checks the result against the clean archive. It updates only the private copy.
Build **both** the standalone and Lab from that same copy. Their native manifests
must match apart from the distinct data directories. Do not reuse a normal
standalone for a diagnostic Lab. Use the regular build instructions, the device
owner checks and a hash-verified rollback.

A diagnostic process opens a new private `panel-*.csv` under its own Zero directory
when SR reaches the resolve. Recording is limited to the private compositor.
The standalone shell probe has no app storage path from this hook. Stop before
2.8 million events. The stream stops at the cap and never wraps. This probe covers the generated group compositor
on SurfaceControl. LSFG direct slots, external endpoints, plain scanout and
the independent Vulkan swapchain path are outside its evidence. The capture
contains numbers only. It includes no pixels, window names or app identifiers.
Compare like workloads, as recording itself has cost.

Run [presentation.sh](../presentation.sh) alongside the trial for independent
overlapping rings from one game layer. Keep a lead-in and at least one second of
continued drawing after the end. Read the complete CSV through a stable copy and use
device monotonic nanoseconds, excluding transitions. Filter the **source** observation
time to a half-open window. A tail may report an earlier request after that window.

```sh
python3 readback.py "$trace" "$begin_ns" "$end_ns" --layer "$ring" --out "$result"
python3 -m unittest discover -s .
```

## Where a current-source request ran out of time

The compositor drains a second bounded mailbox before each new observation.
Only the compositor writes the file. The worker and timeline observer publish
timestamps without waiting for the writer. Overflow invalidates the capture.
The three rows below use the monotonically increasing SR ticket as key.
The analyser joins them to the first new draw of that ticket, including a
buffered draw whose reply arrived first. Repeats never receive a second sample.

* `F` records source time, submit start and return, absolute deadline, a valid
  prefix fence and whether a timeline observer was available.
* `U` records observer or host start, fence wait return and decision, then
  prefix success, wait success and observer use. A missed wait may still
  have a late DSP completion.
* `H` records successful work. It has thread pickup, lease request and
  acquisition, return after releasing the lease, completion after the copy
  and device execution in microseconds. Other times are monotonic nanoseconds.
  The measured completion can slightly trail the code's deadline sample.

Use `current_fence_miss`, `current_response_miss`, `current_after_deadline`
and the `htp_*` timings to locate delay. A missing observation near the
recording boundary has no measured time. The independent draw, transaction
and fence counters remain the delivery evidence.

## Guarded frame matching

New probes add an `I` event for a guarded observation. Six fields give
the result, prior state mask, ledger head, attachment serial, prior frame
and prior serial. No process, surface or buffer handle is recorded.
Results 0–4 are the native matcher results in order (unmatched, latest,
timed, buffer, repeat). 5 means no confirmed ledger, 6 ineligible input,
7 a failed owner or focus check and 8 a conflicting owner or surface.
The state bits describe an anchor (1), uncertainty (2), a previous receipt
(4), all eight image indices present (8), at least 100 ms between commits
(16), overwritten or missing anchor slot (32), pending Present (64),
equal positive increments in publications and attachment serials (128),
a slow recording on the anchor (256) and a conflict between a confirmed
buffer binding and the current head (512). A timed or older image can
legitimately differ from that head. Bits 256 and 512 were added after
the build 54 measurements. A slow recording can already be stale.
From build 62 the probe also records a head published after this commit
(1024), a missing, future or expired commit stamp (2048), the same
timing fault on the ledger head (4096), and an attachment serial that
advanced more than the publication count (8192). A newer head is
compatible with an older timed or buffer match.
The private attachment trial
sets 32768 on its guarded draws. A well-formed ticket adds 16384 even
when matching subsequently fails. Compare `marked_latest`, `marked_buffer`
and `marked_repeat` with `marked_unmatched` and `unmarked_unmatched`.
The private route cannot accept a timed guess or any unmarked source.
No ticket values, process IDs or client handles enter the trace.
The version 2 ledger adds 131072 on a confirmed extended ring and
65536 when the **head** carries an image index of 7 or more.
`extended_head_latest` ties that index to the matcher’s selected frame.
On a timed or delayed match the head may differ from the selection.
Older recordings cannot distinguish a missing tag from an oversized index.
These checks run before the matcher. Equal increments alone do not prove
ownership, freshness, image identity or a successful queue submission.
The unmatched subcounts can overlap. Older recordings lack this event.

## Dock input during play

The series reader retains validated temperatures and clocks in a separate
`thermal` record when any battery reading is nonzero. The entire window
then has no power or energy result. Mixed supply can cross one battery
percentage point. Only the span is reported in that case. Larger changes
invalidate the window. The timing and sensor checks still apply. Dock
power qualification always requires zero battery current and fixed charge.

Use `dock.sh record COUNT` alongside the ring sampler, with four readings
per second plus lead-in and tail. Save standard output as `sensors`.
Run `dock.sh mark FILE` on the active diagnostic CSV to delimit each end of
the observation. Each marker contains uptime, two increasing S records and
uptime again. Use the timestamp field of the second S for readback. Save
the markers as `start.edge` and `end.edge` and the two selected timestamps
as `start` and `end`. The complete source CSV is `trace.csv`.

Run `python3 dock.py DIRECTORY` to integrate only complete readings inside
both marker bounds. A gap, battery current, mismatched source, inconsistent
clock span or slow sensor read invalidates the energy estimate. The result
includes the game, both displays, the rest of the device and measurement
overhead. Report the observed duration alongside watts. A short sample does
not establish a thermal plateau.

## Interpretation

Each line has an event, sequence, observation time, key, six values and callback
overflow count. The callback owns a separate present fence. It hands the descriptor
to a bounded mailbox without waiting. The compositor checks the kernel sync-file
points on following draws and closes every collected descriptor. Invalid timestamps,
overflows and evidence gaps never become positive observations. A pending fence
after 250 ms, an unavailable descriptor or a failed query stays unresolved.

| Event | Key | Six values, excluding unused trailing zeros |
| --- | --- | --- |
| S | Draw | SR source, ledger frame, matching ledger time, SR sample time, jitter phase, flags |
| R | Draw | SR route (4 continuous GPU, 5 continuous NPU), correction (0 absent, 1 recorded, 2 deferred), input W/H and output W/H |
| A | SR source | Actual decision on a deferred correction |
| W | Draw | Neuron job queued, worker start, first fence return, SR return, input ready, done |
| E | Draw | Real target exchange mode (0 off, 1 on, 2 ready), compatible allocations, exchanged, real slot, width, height |
| L | Draw | Generation ready, DSP requested, acquired, call return, allowed, nominal source period |
| N | Draw | Paired SR ticket, worker A/B, requested and returned extras, generation call ns |
| Q | Draw | Composition request, allocated extras, real endpoint, active Zero route, capped extras, plan reason |
| V | Draw | Host start and return around queue submission and fence wait, in that order |
| B | Draw | Native Neuron+ planes offered, used, total destinations including real, send succeeded, host start and return ns |
| G | Draw | Surviving extras, endpoint, queued, cut, previous and current sequence IDs |
| T | Draw | Transaction ID, request time, phase ordinal, surviving extras, float32 interpolation bits, planned time |
| D | Draw | Transaction ID, successful return from the slot presenter, target, desired time argument |
| P | Draw | Transaction ID, framework latch time, callback time, fence signal, status |

The report groups observations by the Zero route recorded at composition.
`gpu` is route 2 and `neuron` is route 3. A zero is `unbound`, while
`missing` means a group had no recorded composition. A group with no
generated picture can still have a route. Use `generated_exact` to count
distinct generated signals with exactly matching layer times and
`real_exact` for endpoints. Keep the request, allocation and group counts
separate. A queue can discard a placed picture before presentation.

For an unqueued group, `*_copy_to_group` starts just before the copy and
ends on entry to the group presenter. This host interval can include a
submission, fence wait and scheduling delays. It cannot isolate GPU time
or establish when the first interpolated picture was ready. A surviving
ordinal gives presentation order only.

The new fields apply only to a direct GPU draw. A zero plan reason leaves
the extra fields unused, including in older recordings. Plan reasons are
1 kept, 2 unobserved, 3 empty (including first frame or duplicate), 4
history refill, 5 missing scene view, 6 reduced by pacing, 7 incomplete
group and 8 unmapped destination. The cap precedes refill and pacing.
The request follows those decisions. Allocation can reduce it again.
The reader preserves actual interpolation fractions for surviving extras.
They need not divide the final group evenly. A pair of distinct nonzero
sequence IDs still requires a separate check against the producer.

The E row describes a queued input that reached the output worker.
It counts the aligned real target retained by Neuron+ or copied to the
real slot. The separate DSP input copy always remains. Start a session
with neuron_exchange=ready for the control and switch to 1 for the
trial. Check real_compatible, real_requested, real_exchanged and real_copied
before comparing intervals. Neither this row nor real_exchanged_pixels
establishes memory bus traffic, successful presentation or scanout.
An older trace with no E rows has no evidence for these counters.

On presenters supporting the optional native Neuron+ blit, each
observed queued send has a B row. Keep the ring-copy path as the control.
A plane is counted in linear_sent only if the presenter borrowed it and
the queued send succeeded. A dropped or cropped phase may disappear before
its group reaches Android. Host duration includes the wait for an output
flight and semaphore export. It does not isolate GPU time. Missing B rows
provide no evidence for either transfer path.

The optional `V` row covers successful calls. A missing row provides no
duration. Submission and wait are host intervals that can include other
queue work. Only GPU timestamps can isolate device execution. Planned time
is the input to the presenter. The target and desired time come from the
actual call to Android, with zeros for an absent setter. Report signed
signal minus target only on a unique signal with a target. Count early
and late signals beyond half a panel period only with a known period.

`signal_gaps_over_1_5_period` counts consecutive distinct presentation
signals more than 1.5 **display** periods apart. The display period comes
from the layer ring. A missing ring leaves that count unknown. The nominal
source period in an L row describes the worker's deadline. It does not
change the refresh threshold. Correction gaps count consecutive source
opportunities where the correction failed, even if cadence stayed regular.

S flags in bit order are new, locked, active ledger, strict tag mode, locked
drawn sample, temporal with nonzero grid strength, motion detail requested,
and a fresh source recorded with the extra resolve. The last two bits are
zero on older traces, which also grouped all NPU work under route 3.
Only count `real_with_post_motion` on a unique endpoint signal. The bit
cannot indicate which pixels changed. Count each new active grid
draw once in a steady, supported configuration. Verify the configuration, route
and dimensions alongside the result. A matching ledger entry alone does not
prove buffer identity. Only claim a ledger age on demonstrated identity.
Without a ledger timestamp the age starts at the compositor observation or SR sample.
The worker intervals include waits and host-side work. They are not accelerator
instruction timings.

L splits `neuron_admission` (the optional wait before taking the DSP mutex),
`neuron_lease` (mutex acquisition and availability check) and `neuron_generate`
(the allowed call). Older captures lack L. N retains its original interval,
which includes contention for the mutex and excludes admission.

For delayed pairs, [spent.py](spent.py) checks the [original
observations](../../measurements/evidence/spent.json) against the two
build records. With `--traces DIR` it also checks the private input
digests and replays each join. A call counts only if the next job has
already claimed the adjacent ticket and entered the queue before the
earlier fence became ready. The first job may predate the interval.
The GPU tail can cover some of this time. A skipped call can free the
worker without making a later picture visible any sooner.

[decision.py](decision.py) locates misses in paired continuous NPU
windows. It takes a game receipt and its private panel directory.
Each trace is replayed only after its hashes and time interval match.
The incoming sample time is carried to the next draw. The log records
S after resolve. These clocks bracket output selection when three new
consecutive draws show consecutive tickets and the two Neuron+ jobs
own the corresponding inputs. Report other hits and misses separately.

For each joined miss, find the first milestone strictly after S. Queue
means worker pickup. Fence means the return from waiting for the input.
The next milestones are SR dispatch, preparation, DSP lease, execution
and publication. These are host observations. A late fence return can
include scheduling delay. A missing H without a later milestone is
`no_reply`. A publication inside the interval is `overlap`. A reply
before the interval does not guarantee that the compositor used it.
Lag and lead are conservative bounds on their recorded subsets.

In [build 60](../../measurements/evidence/game-bound-60.json), the
input fence returned after selection for 795 of the 833 joined misses
in `again`. Worker pickup alone took a median 23.54 ms. In `early40`
the corresponding values were 832 of 863 and 25.57 ms. Without post
motion, `knots40` had no such late fence returns and pickup took
0.037 ms. In [build 54](../../measurements/evidence/game-bound-54.json),
464 misses in `tagrecover` also preceded the fence return. Skipping
spent SR requests cannot by itself remove stalls before those requests.

For Current and Parallel, `contention` joins each fold to the intervals
when Neuron+ held the DSP for generation. Count calls already running
at the sample separately from calls overlapping the HTP lease wait.
Each interval includes the start and excludes the end. Clip to the actual
request and acquisition times, including calls from outside the window.
`occupied_ns / wait_ns` is the measured share of total HTP waiting spent
inside a recorded generation call, undefined for zero wait. Allow for
missing L events, particularly in older captures. A GPU prefix timeout
is separate from a late HTP response. Neither latency nor the overlap
alone tells us what would happen with a different schedule.

A successful D is an attempted picture accepted by the presenter. It is not
presentation. Android defines the [transaction present fence](https://developer.android.com/ndk/reference/group/native-activity#asurfacetransactionstats_getpresentfencefd)
separately from the previous buffer's release fence. P status 0 means a signalled
fence with usable kernel time, 1 pending, 2 absent, 3 ioctl error, 4 fence error
and 5 unusable component timing. A shared signal proves no ordering between those
pictures. A unique signal that also occurs at exactly the same time in the game
layer's ring provides the strongest display evidence here. No inference is made
from absent callbacks or near timestamps. Even a matched observation cannot
measure light from the panel or end-to-end input latency.

## Checking the hardware refresh clock

The optional `panel-sequence.c` probe opens the primary DRM node read-only,
enumerates active display controllers and samples each controller's
[sequence counter and last refresh time](https://raw.githubusercontent.com/torvalds/linux/master/include/uapi/drm/drm.h).
It issues no display or modeset requests. The helper needs permission to
read the device node. No permission or ownership changes are part of this
test. Compile separately from the app, using the Android NDK toolchain.

```sh
"$bin/aarch64-linux-android31-clang" -std=c11 -Wall -Wextra -Werror -fPIE -pie \
    -fstack-protector-strong -O2 -Wl,-z,max-page-size=16384 -o poll panel-sequence.c
```

Start `poll DURATION_MS` just before the window with enough time to cover
both edges. The upper bound is 260 seconds. Retain stdout as `clock.csv`
and its exit code as `clock.ret`. Each M row holds controller, width,
height, nominal Hz, pixel clock, total horizontal and total vertical.
Each R row holds controller, active flag, counter, event time and
monotonic readings around the query in nanoseconds. The probe checks
every 3.2 ms and emits only changes. Record timing and power under the
same instrumentation, including its polling cost.

`series.py` requires one matching output size, allowing rotation, and a
measured period within 3.5% of the layer. It checks sampling coverage
independently of the number of app frames. Only a unique present signal
also seen in the layer ring can be compared to an observed tick. An
exact time match is retained even next to a gap. Otherwise two adjacent
ticks are required. Ties and collisions do not earn a match. The 100 µs
subset also counts the corrected real frames using that same source's
record. The offsets are signal time minus refresh time. The two clocks
may derive from the same kernel event. This checks the timing association
and cannot identify the pixels scanned or when the panel emitted light.

`runs_100us` groups new draws by the number of output transactions,
including the real endpoint. An attempt must contain the sequence of
generated phases starting at one followed by the real endpoint. It is
complete only when every phase has a unique match within 100 µs. A
consecutive run additionally needs adjacent hardware counters in that
order. Correction and post counts describe the source of a consecutive
run. They do not assert that generated pixels used corrected history.
Labels count once across consecutive runs. The strict subset also
requires both the attachment guard and a locked draw. Divide by all
source opportunities when assessing a requested multiplier. Group
counts alone omit draws with missing transactions or a shorter output.

`chains_100us` checks the boundaries between those runs. Each entry
counts qualifying sources (`n`), uninterrupted segments and the longest
segment in sources. The next draw must be adjacent in the trace, keep
the same group size and start on the tick immediately after the prior
real endpoint. The strict motion check also requires adjacent producer
frame numbers, strictly increasing timestamps and the next RGSS phase.
A missing match or a recorded repeat breaks the chain. For example,
300 complete quartets could give a single chain of 300 or hundreds of
short chains. Only the former covers 1,200 uninterrupted refreshes.

## Comparing schedules

Put each window's `trace.csv`, `start`, `end` and `ring` in its own directory.
Include all three of `start.edge`, `end.edge` and `sensors` when recording
dock power. Name windows in time order within one run. For example, from this
directory run

```sh
python3 series.py "$run" normal early current parallel --out "$run/series.json"
```

This repeats the full join and rejects incomplete layer rings, mixed routes
and overlapping windows. It retains summary distributions and hashes of the
inputs and the per-draw join. Keep the numeric traces privately. Save the
build, profile and scene description with the output.

The `source_runs` counts explain how much four-frame evidence the window
actually contains. They follow new draws even when no unique signal
arrives. A run requires increasing producer time, consecutive ledger IDs
and a phase step of one modulo four. A missing time breaks a run and
a repaint cannot extend it. `skip` counts jumps in IDs, including the
`skip_one` subset that advance by two. `last_four` counts overlapping
four-draw windows and `four_locked` requires bit 4 on all four drawn
samples. `motion_with_four_locked` counts recorded motion at those
endpoints. Treat an incomplete window at the left edge as unknown.
The compositor can have older samples, a different orientation or an
invalidated history. The pattern alone cannot establish eligibility.

The `joint` counts require the same real endpoint to have a unique signal
and an exact timestamp in the game layer. `opportunities` counts new inputs
on an active SR route. `corrected`, `motion` and `both` require the
corresponding decisions on that draw. A repeated draw cannot improve these
counts. `linked_*` additionally require a label and count only the first
matching endpoint per (frame, producer timestamp). The label-to-signal
interval is diagnostic. A label may have been reused across draws and, in
unguarded mode, may belong to a different image. Treat the period from
observing a source to a signal separately from any estimate of image age.
