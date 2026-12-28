# Preparing the ordinary and post-motion pipelines

On 28 December 2026, sharing the descriptor layout reduced the first
ordinary-to-post switch from 2.03 s to **696 ms** on the Thor. A cache
containing both programs brought the next switch below 4 ms. The unprepared
first switch still stalls. Keep the build flag off by default.

These offscreen replays used an Adreno 740 at 615 MHz, Turnip
27.0.0-devel (3782594234), a 24-frame jittered input and 1920×1080
output. The times below describe recording, GPU queries and fence waits.
They do not measure game delivery or scanout.

The separate [cold-start trials](POST_START.md) cover the first use of
each mode, including partial caches, continued spatial presentation,
the first temporal fence and the detector's response to a long input gap.

## Switching modes

CG ran 28 fresh processes at 960×540. W used workspace 6b968ed2 and P
used the public export 38110612. Suffix 0 selects the default build.
Suffix 1 enables `JSR_POST_SHARED_LAYOUT=1`. Both use the same 39 shader
modules and the [checkpoint writer](TURNIP.md#optional-layout-compatibility-trial).
The driver disk cache was disabled. Each group started with an empty
application cache. The first process populated one mode. The next
process started in that mode and requested the other at frame 12.
Verification regained lock at frame 19.

| First switch | Default record ms | W guarded ms | P guarded ms |
|---|---:|---:|---:|
| Ordinary → motion | 2033.518 (W) | 695.904 | 695.918 |
| Motion → ordinary | 1362.918 (P) | 34.812 | 34.959 |

Both directions were measured once for each guarded build. Only one
default source was tested per direction. A warm mixed cache gave
**3.047–3.838 ms** at frame 19 in the eight fresh-group repeats and
reverse switches. In the two migration groups we first populated both
modes with the default build, then ran its guarded counterpart against
the same file. The first ordinary half pass cost 34.673 ms in W and
34.610 ms in P including recording. Switching back to the default build
took 3.400 and 3.690 ms. This cost occurs once when the extra layout is
missing. The two cache-disabled controls kept ten ordinary inputs and
wrote no cache.

All 672 frames had the expected layout, program state, source order,
clock and correction count. Each switch plan produced one digest over
the full sequence, matching the earlier CX run of the original layout
experiment. All 26 enabled runs reached the final file size before
teardown. That check used a file size observation. The harness separately
checked file digests between processes. A render-thread cache snapshot
took at most 0.468 ms. Asynchronous writes reached 8.684 ms. The final
writer drain still runs on orderly teardown. Driver feedback alone
reported hits even on cold runs, so the comparisons use observed CPU
time and file continuity.

## Preparing the second mode during ordinary draws

A private worker reduced the first switch to **10.751–14.058 ms of recording**
with a 60 Hz input stream. This needs lead time. It leaves the initial cold
start intact. The results below use the same two source revisions, all 39
original modules, the shared layout and an application cache in each process.

The first worker (PG) compiled the post resolve, decide, pin and half passes
into a snapshot of the ordinary cache. The second (PN) also prepared the
registration compute pipeline. It ran registration, pin, half, decide and
resolve in that order. Going back to ordinary only required half. The renderer
checked for completion before each draw and merged a complete private cache
on the same device. It discarded partial work. Neither worker submitted frames.

Each short trial used 24 frames at 540p. Preparation began after recording
frame 7. Both arms paused for 1.5 s before requesting the other mode at frame
12. These are recording times at frame 19 in milliseconds.

| Trial and direction | W control | W prepared | P control | P prepared |
|---|---:|---:|---:|---:|
| PG ordinary → motion | 704.770 | 33.389 | 698.894 | 32.827 |
| PN ordinary → motion | 700.672 | 3.615 | 691.853 | 3.780 |
| PN motion → ordinary | 36.527 | 3.332 | 36.326 | 3.222 |

PN timed registration directly. Its foreground call fell from 26.986 ms to
0.009 ms in W and 27.657 ms to 0.009 ms in P. An ordinary-only PN session
saved 765,321 bytes with both modes prepared. A fresh process loaded the
file and switched in 3.793 ms. All 32 short runs matched the earlier
full display digests for their plans, including cancellation and shutdown.

Without the pause, the worker missed the switch. PG cancelled at frame 19.
PN cancelled at the request on frame 12, after three short calls. Recording
still took 3.041 ms longer than control in W and 7.604 ms longer in P.
A launch at 23 immediately followed by shutdown waited 628.024 ms in PG
and 32.816 ms in PN. This tests one interruption point. Closing during a
longer driver call can still block until the call returns.

### Continuous input

PH and PV used the corresponding workers with no inserted pause, eight
loops of the same 24-frame input and an empty cache per process. Work
started at frame 48. The request changed at 144 and lock returned at 151.
Each row below pairs a fresh PV control with one prepared run. The first
two columns of times cover frame 151 recording. The last column covers
that entire prepared input through the fence, including the copy.

| PV input | Control ms | Prepared ms | Prepared fence ms |
|---|---:|---:|---:|
| W 540p | 723.280 | 10.751 | 14.364 |
| P 540p | 714.400 | 11.864 | 15.322 |
| W 720p | 726.764 | 14.058 | 18.223 |
| P 720p | 722.632 | 12.424 | 16.596 |

PH still took 47.266–50.772 ms to record the prepared switch. PV spent
1,025–1,052 ms preparing in the background and merged on frame 110 or 111.
Across the 384 paired PV inputs on frames 48–143 neither arm exceeded
16.667 ms to fence. At the switch, all four prepared inputs finished
within 25 ms and one exceeded 16.667 ms. Each prepared run used post
motion from 154 instead of 155, for 38 versus 37 sources. The paced runs
omitted image readback, so they cannot establish pixel equivalence.

The first PH attempt stopped when the scorer mistook a verification pass
for a lock failure. The complete rerun checks the verdict independently
from the cumulative lock count and rotation. Both earlier stock 720p
controls changed to PASS at frame 55. The paced 720p runs retained PASS
through 143, then reset at the mode change. The 540p runs stayed at NONE.
Rotation and the phase vote remained zero on every voted frame.

The [preparation evidence](evidence/turnip/post-prepare.json) retains both
complete sets of matched runs. `record_ns` in short runs covers frames 7
and 19. In paced runs `active_us` holds the 96 pre-switch fence intervals,
`record_ns` and `busy151_us` describe frame 151, and `elapsed_us` spans
input 48 through completion of frame 191. Times include one sample per
build, direction and schedule. This is offscreen timing only.

## First eligible draw with the guarded worker

The [opt-in worker](TURNIP.md#optional-preparation-of-the-other-mode)
starts after recording the first eligible continuous draw. With enough
lead time, every measured switch finished within one 60 Hz period. A
request on input 12 came too soon. The initial lock still took about
1.38 s of recording in ordinary mode with an empty cache.

PZ used the same inputs, driver and 39 shader modules as the earlier
trials. W applied the worker to d8c0d046 and P to 38110612. The renderer
changes match 31e10dc7 and f7b16c0 respectively. Both builds used
`JSR_POST_SHARED_LAYOUT=1` and `pipeline_cache=1`. Suffix 3 adds
`JSR_POST_PREPARE=1`. Suffix 1 runs the shared layout alone. The harness
timed foreground calls and observed the worker from the renderer.

At 60 Hz the worker started on input 7 and merged on 69–71. We requested
post motion on 144. The table shows recording and time from input through
the fence on 151, the first locked draw after switching. Each row compares
two fresh processes with empty caches and no inserted pause.

| PZ input | Shared record ms | Prepared record ms | Shared fence ms | Prepared fence ms |
|---|---:|---:|---:|---:|
| W 540p | 725.678 | 10.060 | 730.056 | 13.744 |
| P 540p | 718.534 | 9.472 | 722.289 | 12.886 |
| W 720p | 719.694 | 10.507 | 724.105 | 14.578 |
| P 720p | 726.012 | 10.385 | 730.360 | 14.521 |

All 544 pairs on inputs 8–143 stayed below 16.667 ms through the fence.
Their peak was 7.859 ms. The prepared runs used post from input 154,
one source earlier than the shared controls. These are single offscreen
samples. The paced runs cannot establish display equality or scanout.

The early requests came 67–69 ms after the fence on input 7. The worker
cancelled on 12 and retired on 13 without merging. Recording the switch
on 19 took 720.719→726.788 ms in W and 718.028→713.000 ms in P. Both
arms used post only on 23. Early cancellation protects correctness, with
no reliable timing benefit.

Seven separate unpaced runs matched all 168 display frames by full
sequence digest. With a 1.5 s pause before switching, both directions
took less than 4 ms. A W session with only ordinary draws saved both
modes in 765,321 bytes. A fresh shared-only process loaded the identical
file and switched in 3.785 ms. With work still pending, teardown took
90.109 ms and saved just 525,249 bytes. This is one interruption point.
Renderer destruction can wait for a driver call in progress.

The [PZ evidence](evidence/turnip/post-ready.json) retains the complete
19-process run and identifies the interrupted eight-process attempt that
was excluded. `record_ns` covers inputs 0, 7 and 19 or 151. `busy_us`
spans input 8 up to the request, excluding the request itself.
`request_us` measures lead time from the input 7 fence.

## A smaller coarse-search loop

The separate [strip1 experiment](evidence/turnip/strip1.frag) slides one row
through the 12-column search window. It retains row-major order. The
cold CF comparison measured two fresh processes per arm and size. Their
full output digests matched. Median pipeline creation and first locked
recording times in milliseconds were as follows.

| Input | RW1 coarse | Strip1 coarse | RW1 record | Strip1 record |
|---|---:|---:|---:|---:|
| 540p | 1015.394 | 79.478 | 2015.884 | 1082.303 |
| 720p | 1019.088 | 79.678 | 2023.636 | 1081.524 |

The paced CT trial used the same shader binaries, no display readback
and a requested 60 Hz. Each process warmed for 72 inputs, then measured
five cycles of 24. At 540p the order was RW1, strip1, strip1, RW1.
At 720p the order was reversed. We paired adjacent processes by source
index, phase, loop, cumulative lock and grid counts, and clock. All 480
pairs matched. Each process reported 181 post sources across 192 inputs.
The post count is aggregate. Display equality comes from CF.

| Input | RW1 GPU median µs | Strip1 median µs | RW1 p95 µs | Strip1 p95 µs | Paired GPU saving µs | Paired fence saving µs | Faster pairs |
|---|---:|---:|---:|---:|---:|---:|---:|
| 540p | 8454.0 | 8419.0 | 8581.0 | 8548.0 | 36.0 | 36.5 | 240/240 |
| 720p | 9523.0 | 9551.5 | 9610.0 | 9644.0 | -31.0 | -19.5 | 17/240 |

Savings are medians of paired differences. Fence time includes the copy.
All 24 source medians improved at 540p and all 24 worsened at 720p.
Keep this as an experiment. The compilation saving is substantial, but
the 720p regression repeated in both orders.

## Recheck

[Portable evidence](evidence/turnip/post-cache.json) records archive,
input, build, audit and display hashes. In the switch runs, `record_ns`
covers frames 0, 7 and 19. `cache_bytes` gives sizes on entry, before
teardown and on exit. Layout codes are inactive (`-`), ordinary (`O`),
ordinary with shared bindings (`S`) and motion (`M`). The alignment
digest covers each measured frame's index, source, loop, phase, locks,
corrections and clock in that order. Private clips and cache payloads
stay outside this record.

## Returning after a different driver

QU used 20 fresh Android processes in two groups. Each group ran both
drivers against **one** private directory for pipeline data. The order
was reversed for the second group. Both builds consumed the same 39
shader modules at revision d1da9992. The separate-file build set
`JSR_POST_DRIVER_CACHE=1`. The shared-file build used the default
policy. All but the first control in each group set `pipeline_cache=1`.
The [qualification rules](TURNIP.md#separate-shared-caches-for-the-two-tested-drivers) keep the original file for rollback.

Each launch replayed 24 labelled 960×540 inputs with the same four
jitter positions. The 1920×1080 readbacks matched by driver, both for
the first picture and for the complete sequence. The 480 inputs had
340 confirmed labels and 280 motion corrections. The software control
used a 160×96 center crop and checked that an unqualified driver
left the legacy file alone. It contributed no timings to the table.

**Shared** and **Separate** sum the time spent recording inputs zero
and seven in one process after the other driver ran. Those inputs
built six spatial and nineteen temporal pipelines, respectively.
**First** and **Temporal** are the two components for Separate.
**Open** is the cache read and Vulkan cache creation included in
First. Times are milliseconds. Each launch used fresh temporary
paths with Mesa disk caching disabled. These are offscreen CPU
recording intervals, with no estimate of game frame rate.

| First driver in group | Driver measured | Shared | Separate | First | Temporal | Open |
|---|---|---:|---:|---:|---:|---:|
| Turnip | System | 1409.886 | 20.154 | 4.486 | 15.668 | 1.174 |
| Turnip | Turnip | 2252.441 | 7.375 | 3.886 | 3.489 | 1.605 |
| System | Turnip | 2249.430 | 7.214 | 3.736 | 3.478 | 1.572 |
| System | System | 1411.969 | 20.018 | 4.596 | 15.422 | 1.306 |

The qualified files prevented repeated cold starts on both drivers.
A first run with no matching file still took 2,273.506 ms on Turnip and
1,414.654 ms on System. The two System returns in the table still spent
11.449–11.634 ms creating the temporal pipelines. The two most expensive
calls were coarse search (3.166–3.262 ms) and the post-motion correction
(2.045–2.124 ms). Pipeline creation times include driver work even with
a populated cache. The measurements give no per-shader cache-hit signal.
Keep the build option disabled by default pending gameplay checks.

For Turnip and System respectively, migration took 7.382 and 21.853 ms.
Another return after the other driver ran took 7.478 and 20.770 ms.
The original build after rollback took 7.397 and 21.468 ms.

In each group, the separate-file build first imported a matching
legacy file and checkpointed without a final save. The other
driver rejected that legacy file and created its own. Further
launches exercised normal saves and another suppressed final save.
Both drivers kept the legacy bytes intact until the rollback launch
successfully reused them. The [records](evidence/post-drivers.json)
index each file by size and digest and include the readback digests
for each process. Omitting a final save still drains the checkpoint
writer. It models only one part of abrupt process termination.

From the workspace root, recompute the tables and checks locally.

```sh
python3 -B -m unittest discover -s integration/droiddeck-dev/zerosr/tests/quality -p test_zerosr_post_cache_evidence.py
python3 -B -m unittest discover -s integration/droiddeck-dev/zerosr/tests/quality -p test_zerosr_post_prepare_evidence.py
python3 -B -m unittest discover -s integration/droiddeck-dev/zerosr/tests/quality -p test_zerosr_post_ready_evidence.py
python3 -B -m unittest discover -s integration/droiddeck-dev/zerosr/tests/quality -p test_zerosr_post_drivers_evidence.py
```

To reproduce the trial module from the ZeroSR directory, use the Android
NDK 28.2.13676358 shader tools in the shell search path. Compare the result with
`strip.programs.strip1.coarse` in the evidence.

```sh
tmp=$(mktemp -d)
glslc -O measurements/evidence/turnip/strip1.frag -I compositor -o "$tmp/strip1.spv"
spirv-val --target-env vulkan1.0 "$tmp/strip1.spv"
sha256sum "$tmp/strip1.spv"
```
