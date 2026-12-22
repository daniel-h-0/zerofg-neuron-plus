# Answers to the ZeroFG lab notes

These replies cover the lab's 17–19 December notes. Measurements refer to
the builds named in each section. For current behavior, see the
[Zero 04 release and newer source](README.md), [worker comparison](../../docs/validation.md#shared-search-and-camera-scratch)
and [released Zero 03 check](#10-the-sm8850-phone-test).

- [Sections 8–11 · Jitter, GPU scaling, the SM8850 app result and the upscaler API](#reply-to-sections-8-through-11)
- [Section 7 · v81 stage timings](#reply-to-section-7-of-the-notes-added-19-december)
- [Section 6 · Worker builds, reload counts and timing checks](#reply-to-section-6-of-the-notes-added-19-december)
- [Licensing, other sizes and the shared motion record](#the-three-decisions-answered-19-december)

The 19 December additions include two local Thor runs. The fit stage ran in Gloomwood at
17:28 UTC and the motion record producer ran on synthetic input at 21:27 UTC.

## 1. What does mode 70 cost per pair at 720p ×2 on the Thor, frame generation only?

**One figure exists, and it is a best case: 2.463 ms median, 2.710 ms at the 90th percentile.**

It was logged on 16 December from
[neuron_fg_bench.cpp](thor-npu/ideas/jitter_trial/neuron_fg/neuron_fg_bench.cpp). What it covers:

- the wall time of `zfn_generate` in the client, for one midpoint per pair
- 1280 × 720, mode 70, four workers, corner 1, plain `zfn_open` (the worker keeps its VTCM allocation for
  the session and refills the pixels in it on every pair)
- the timed calls follow 4 warm-up calls. The program times 20 unless told otherwise, and the log entry does
  not give the count
- three input pictures: one Gloomwood frame and two copies of it shifted 8 and 16 pixels sideways. The pairs
  cycle through them, so every third pair goes from the 16-pixel copy back to the unshifted frame

A sideways shift of a still picture is about the easiest motion there is, so read this as the floor. The same
run logged 4.983 ms (90th percentile 5.085 ms) at 1920 × 1080. Only the log line was kept. The program's
raw output was not.

**Mode 70 on real motion, frame generation alone, at 720p: not measured.** The nearest records all have
ZeroSR running beside it and a 1080p worker, so they are not the figure you asked for:

| Record | What was timed | Figure |
|---|---|---|
| [HVX.md](thor-npu/ideas/jitter_trial/suite/HVX.md) | Mean time inside the generation service, paired 1080p worker, F1 replay at 60 Hz | 8.644 ms before, 8.364 ms after the motion changes |
| [PAIR.md](thor-npu/ideas/jitter_trial/suite/PAIR.md) | Whole pair, SR and generation, per-pair lease, 720p in, 1080p out | 13.27 to 15.68 ms median, by source |
| [THOR.md](thor-npu/zerofg/bench/resident/adaptive/joined/protect/worker/THOR.md), arm A | Generation within an isolated SR-plus-generation loop, 32 synthetic 720p inputs | 9.94 and 14.44 ms median in its two cases |
| [PATHOGENIC.md](thor-npu/ideas/jitter_trial/suite/PATHOGENIC.md) | Neuron+ average during play | 6.07 ms standing still, 9.43 ms in motion |

Your run and the 2.463 ms run made the same call with the same settings: plain `zfn_open`, 720p, mode 70,
four workers, corner 1, one midpoint. They differ in content (96 pairs of game footage against a shifted
still), in chip and in the worker binary. The Thor run did not keep the worker's counter line. By the code
it reloaded on every continuing pair, as yours did, so the reloads do not separate the two runs; the reply
to section 6 below explains the count. The records in the table differ from both in a further way: they
open with the per-pair cache policy (`ZFN_CACHE_PAIR`), which gives the VTCM back after every pair so that
ZeroSR can use it in between.

**To split a pair's cost on your phone:** the source in this folder adds an optional timing read,
`zfn_last_timing` ([timing.h](thor-npu/zerofg/bench/resident/present/link/timing.h)). After a successful
`zfn_generate` it returns the round trip, the owner's time and six stage times measured on the DSP: input,
preparation, search, planning, drawing and flush. The stage times exclude the VTCM acquisition and release.

To get it, prepare the tree with the three steps under "Applying the engine patch" in the [README](README.md):
the earlier patch, this folder's patch, then the new files, which include `timing.h` and `timing.hpp`. Then run
`bash build_inline.sh "$out" timing` with the NDK, and build client, owner and worker from that same tree. The
host tests pass on that tree. Since 19 December the client, both owners and the v81 and v73 workers have
also been built from this repository on a Linux host. [BUILDING.md](BUILDING.md) has the commands; build
the owners with `build_workers.sh`. Nothing from that build has run on a device, and the timing read has
not been run on SM8850.

## 2. Is there a supported way to feed frames that are not 16:9?

**Yes, with host-side fitting.** The Neuron+ client still accepts only
1280 × 720 and 1920 × 1080. Each height has a compiled worker.
[`zfn_open`](../../bench/resident/present/link/inline.cpp) returns
`ZFN_INVALID` for any other [geometry](../../bench/resident/planes.hpp).

In Zero 04, **Frames → Other output sizes → Fit to NPU**
pads or scales a copy for the worker and maps the result back. The NPU
generates the frames. **Real frames only** is the default at unsupported
sizes. The [continuous scaler](thor-npu/ideas/jitter_trial/suite/droiddeck/README.md#render-size-and-neuron-fitting)
still uses the actual scene and target. See the [earlier fitting tests](#other-sizes).

## 3. Is there a power or clock request a host should make before timing the worker?

**No separate request. Each worker makes its own when it starts. The host only chooses the corner.**

Neuron+ (HVX). At bind the worker calls `tf_power` with mode 1 and the corner from `zfn_options`
([worker.cpp](../../bench/resident/worker.cpp), `activate`; [tf_power.cpp](../../rpc/tf_power.cpp)). That request:

- powers HVX up
- switches DCVS off and pins the core and bus voltage corner, minimum, target and maximum alike
- disables sleep and asks for 40 µs latency

`corner` is 1, 2 or 3: turbo, nominal plus, nominal. DroidDeck asks for corner 1 and four workers, and the Thor
records that state their settings used the same. If the request is refused, the bind fails and `zfn_open` does
not return a session, so a session that opened had its request accepted by the DSP's power interface.

The [ZeroSR HTP worker](thor-npu/ideas/jitter_trial/npu_sr/zsr_npud.cpp) requests performance
mode with DCVS off, maximum core and bus voltage corners, sleep disabled,
40 µs sleep latency and 100 µs RPC control latency. If the request is
refused, the worker continues and prints
`warn: HTP performance power vote refused; running at default clocks`. That line is worth looking for before
trusting an HTP timing.

An accepted request is not proof of the clock a phone then ran at. We have no reading of the clocks actually
granted on SM8850, and none of thermal limits on either chip during these runs.

## Also for the public ZeroFG source: one synchronization fix

[zerofg-c9c8f14-clean-sync.patch](zerofg-c9c8f14-clean-sync.patch) is an eight-line change to
`src/df/df_context.cc` at commit `c9c8f14` of the public repository. Its base is that commit's copy of the
file (blob `a916200c`).

- The patch search reads the camera start from the shared cleanup buffer. `RecordPicturePart` then clears
  that buffer with `vkCmdFillBuffer`. The last compute barrier does not cover the transfer stage, so the clear
  is not ordered after the read.
- The Khronos validation layer reports it as `SYNC-HAZARD-WRITE-AFTER-READ` on `vkCmdFillBuffer`, with the
  prior use a storage read in `vkCmdDispatch`.
- The patch widens that one barrier to include the transfer write. It adds no command.
- Check on file, desktop Linux Vulkan with synchronization validation: four configurations (RGBA8 and 10-bit
  output, automatic and compatibility paths) in each of two build variants, plain and direct output. Each went
  from 3 reported hazards to 0, and the log counts 48 matching output image hashes, 6 per configuration.
- It has not been run on a phone. Whether the unordered clear ever shows in a picture on a real driver is
  not known. The validation layer reports the missing ordering, not a visible fault.

The [current Android backport](thor-npu/ideas/jitter_trial/suite/droiddeck/gpu/README.md#engine-and-abi)
orders the clear **before** the search and preserves the scene-cut decision
across generated phases. [ZeroFG PR 8](https://github.com/ZeroFGLabs/ZeroFG/pull/8)
carries the upstream changes. Keep the patch above for the older
`c9c8f14` tree only.

## Reply to section 6 of the notes (added 19 December)

This replies to section 6 of the lab notes as it stood at lab commit `66dbc881` (19 December, 01:11 UTC).
Each statement is read from the code or taken from a record on file, and says which. Nothing here was run on
a device, and nothing here is measured on SM8850.

**The synchronization fix.** Thank you for taking it into the core, and for the check with synchronization
validation: 10 hazard errors on the cleanup buffer's clear without it, none with it, identical output. That
is a second confirmation, independent of the one above.

### Building the workers and the client for v81

[BUILDING.md](BUILDING.md) and [build_workers.sh](build_workers.sh) are new in this folder. On 19 December
the v81 workers (720 and 1080), both owners and both clients (with and without the timing read) were built
on a Linux host from a fresh clone of this repository, with Android NDK 30 and Hexagon SDK 6.4.0.2 and
nothing else. Two separate builds, in two folders, gave byte-identical clients and owners. The workers were
inspected (Hexagon ELF, flags `0x81`, soname set). A worker does not come out the same byte for byte twice,
even from one tree, and it embeds the linker's command line with the build's own paths. **Built and
inspected is all: none of these files has run on a device, v81 or v73.**

Two things the earlier text of this folder did not say:

- **Build the owners with `build_workers.sh`, not with `bench/resident/build.sh`.** The older script leaves
  out [owner_stack_init.cpp](../droiddeck/workers/owner_stack_init.cpp), which the app's owners link. It
  raises the stack of the FastRPC thread on the DSP from the 16 KiB default to 128 KiB before the first
  call. Its comment gives the reason: at 720p and 1080p the deepest motion paths need more than 16 KiB once
  non-scrolling 3D motion comes in. That was written for v73. Whether v81 needs it has not been tested.
- **`ARCHS=v81 bash integration/droiddeck-dev/build_workers.sh build/workers`** builds the v81 workers from
  the NDK and the Hexagon SDK alone. Before, the two scripts here that build the app's v81 workers
  (`workers/compile.sh` and `phone/compile.sh`) also needed QAIRT and the models.

The reason this folder's README gave for not having built from the repository, different paths to the RPC
helpers, was not an obstacle: the four `tf_*` helper sources in `rpc/` differ from the workspace's in
comments only. The README now says what was built.

### Why 90 reloads in 96 calls

**Your count is the one the code produces for a plain `zfn_open` at 720p, on any chip. It says nothing about
v81.** All of this is read in the code.

- At 720p a plain `zfn_open` asks the worker for cache layout 3
  ([`open_session`](../../bench/resident/present/link/inline.cpp)). The worker then holds both full
  source frames and two small motion images in VTCM for the whole session.
- With that layout the worker does not rely on the local pixels from one call to the next. On every pair that
  continues a sequence it copies the previous real frame, 3,686,400 bytes, from the shared buffer into VTCM
  again. The [worker](../../bench/resident/worker.cpp) increments `reloads`
  and [`prepare`](../../bench/resident/engine.h) performs the copy.
- The check that could notice lost local memory runs only under an experimental layout that no `zfn_open`
  call can ask for. `losses` counts only there, so `losses=0` carries no information about your phone.
- So `reloads` = calls − sequence starts. A sequence starts on the first call, after `zfn_reset`, and whenever
  A is not the previous B (same slot and ID; in a clocked session the same timestamp too).
- 96 calls and 90 reloads are 6 sequence starts. Your notes say a new window calls `zfn_reset`. Six windows
  of 16 pairs would give exactly that. Was that the layout of the Spider-Man 2 run?
- Our 2.463 ms figure on the Thor came from the same plain open with continuous pairs
  ([neuron_fg_bench.cpp](thor-npu/ideas/jitter_trial/neuron_fg/neuron_fg_bench.cpp)). By the code it
  reloaded on every timed pair too. Its counter line was not kept, so this is derived, not read from a log.
  The reloads therefore do not separate your run from ours.

**The per-pair cache policy would not have avoided them.** `ZFN_CACHE_PAIR` comes with
[neuron.patch](../droiddeck/neuron.patch). The `bench/` sources on `main`, from which your notes say
`libzfn.so` was built, do not have it. With it the worker takes VTCM at the start of each call, asks for the same layout 3, refills both
frames, and gives VTCM back at the end, so that ZeroSR can use VTCM between pairs. The counter stays
calls − sequence starts, and each call pays one VTCM acquisition and one release on top.

**No open call keeps the pixels in VTCM and skips the copy.** `ZFN_CACHE_LEVELS` and `ZFN_CACHE_DIRECT` read
`reloads=0` because they keep no full-resolution pixels in VTCM at all. Search and drawing then read the
frames from the shared buffers. That is a different memory path, not the same work minus a copy, and we
have no 720p timing for either. Our only comparisons of that kind are at 1080p on the Thor, where the layout
is different. There the final local-memory path was faster than its direct-memory baseline in all 24 matched
cases.

**What a reload costs.** Measured on the Thor only (v73, 720p, layout 3): the whole preparation stage, of which the reload is one part, took about 0.36 to 0.37 ms a pair.

- That is the range of 41 group medians in our timing summaries of 13 and 14 December: 1,514 rows in 16
  files (one run can appear in more than one file), modes 29 to 55, the replay harness and not `zfn_open`
  sessions.
- The reload alone was never timed.
- For SM8850 nothing is measured.

From your own two counters, `service_ns` is 98 % of `total_ns` (8.99 of 9.16 ms a call). `service_ns` is
the owner's clock around its FastRPC call to the worker, so the time is inside that call and not in the link
between client and owner. Those counters do not split it further. The stage times do.

One more point on the comparison in your notes: the 6.07 and 9.43 ms in PATHOGENIC.md are from the 1080p
worker (a 1280 × 720 scene resolved to 1920 × 1080), running beside ZeroSR in a game. They are not a 720p
plain-open figure.

### Before you time

Everything in this list is read from the source. None of it is measured on SM8850.

1. **Open with plain `zfn_open`, as your first run did.** `ZFN_CACHE_DEFAULT` is the same request. Do not use
   `ZFN_CACHE_PAIR` for frame generation alone: it keeps every reload and adds a VTCM acquisition and a
   release to each call, and the stage times leave those two out. The probe's `pair` mode described in
   INLINE.md opens with `ZFN_CACHE_PAIR`, so for frame generation alone time from your own harness.
2. **Make each window one sequence.** A is the previous B, with the same slot and ID. Call `zfn_reset` only
   between windows. The first pair of a window has no reload. It loads both frames instead, so its
   preparation stage is different work. Report first pairs apart from the rest.
3. **Check the counter line at close.** For N calls in W windows it reads
   `local calls=N reloads=N−W losses=0`. Fewer reloads means a sequence broke inside a window.
4. **Workers and corner.** DroidDeck opens with mode 70, 4 workers and corner 1 unless its config file
   changes them. By your notes the first run used the same. Corner 1 asks for TURBO, 2 for NOM_PLUS, 3 for
   NOM. Client, owner and worker refuse every corner outside 1 to 3, so TURBO is the highest an open accepts.
5. **The clock vote is the worker's.** It votes once, at open, when the buffers are attached: HVX on, DCVS
   off, core and bus held at the corner, sleep off, 40 µs latency. It drops the vote at close. The host side
   asks for nothing about clocks or latency, and does not need to: by the code, an open that succeeded had
   both power calls return success. That holds for your first run too, whatever the shell process asked for.
6. **A refused vote fails the open.** If either power call returns an error, the owner prints
   `owner failed: attach rc=<code>` and `zfn_open` returns `ZFN_FAILED`. The line goes to the owner's stderr
   only, so keep that stream. The same line covers every other failure while the buffers are attached. An
   accepted vote prints nothing, and nothing in this path reads back the clock the DSP then runs at. The
   `HTP performance power vote refused` line belongs to the ZeroSR daemon (`zsr_npud`). Neuron+ has no line
   like it.
7. **The timing read.** Call `zfn_last_timing` after each successful `zfn_generate`, on the same thread,
   before the next call or `zfn_reset`.

   | Field | What it covers |
   |---|---|
   | `round_trip_ns` | Client send to completion |
   | `owner_ns` | The owner's FastRPC call. It is part of `round_trip_ns` |
   | `input_ticks` | Cache invalidation of the incoming frame. Both frames on a first pair |
   | `prepare_ticks` | The reload on a continuing pair, the copy of B with its luma reduction, the small motion images, and a full-frame comparison when the worker suspects the two frames are the same |
   | `search_ticks` | The block search and the decisions made on its result |
   | `plan_ticks` | Refinement and planning |
   | `draw_ticks` | Drawing the output |
   | `flush_ticks` | Cache flush of the output |
   | `cut` | 1 when the worker judged a scene cut |

   Two stages depend on content. The block search runs only for a pair the worker classes as motion and has
   not fitted as a whole (`sheets.active`, `projected` or `scroll.active` in `adaptive/pipeline.h`). The
   refinement runs only for such a pair, and not on a cut. Keep still pairs and cut pairs apart from moving
   ones.
8. **What the timing read leaves out.**
   - FastRPC transport and dispatch. That is `owner_ns` minus the six stages.
   - Everything done at open: the vote, the VTCM acquisition, the worker threads, the buffer mapping.
   - Any wait on your side before the call.
   - Time per worker. Each stage is wall time across the pool.
   - A sample, in three cases: before the first completed call, after `zfn_reset`, and after a split
     delivery (a progressive session).
   - A tick unit checked on your chip. The source assumes a 19.2 MHz counter, 19,200 ticks a millisecond.
     The six stages run inside the owner's call, so their sum cannot exceed `owner_ns`: a sum above it means
     the unit is wrong, and a sum far below it does not settle the unit. On the Thor, in the replay client
     and at that unit, a row's six stage medians add up to a median 93 % of its median call time over the
     same 1,514 rows, 0.27 ms less than the call.

### Changed in answer 1 above

- "the worker keeps its VTCM for the session" now says that the allocation is kept and the pixels are
  refilled on every pair.
- "its reload count cannot be set beside your 90 in 96" is replaced. The count follows from the code.
- The last paragraph now says what has been built from this repository, and names `build_workers.sh` for
  the owners.

### Your testbed's timing print (commit `dfcf0ae1`, 19 December 01:58 UTC)

Read, not run. The structure your testbed declares by hand matches
[timing.h](thor-npu/zerofg/bench/resident/present/link/timing.h) in field order and size: two IDs, the
round trip and the owner time in nanoseconds, six 32-bit tick counts in the order input, prepare, search,
plan, draw, flush, then `cut`. `ZFN_OK` is 0, so the `== 0` test is right, and a call that has no sample is
skipped as it should be.

Two things from "Before you time" that the print does not do yet:

- It puts every sampled pair into one median. The first pair after a reset does different work, and cut
  and still pairs do less. `cut` is counted, but those rows stay in.
- It divides by 19,200 without checking that unit on your chip. One comparison per row would do it: the
  six stages must not add up to more than the row's `owner_ns`.

## The three decisions, answered 19 December

Section 6 of the notes gave the lab's view on three points that were the repository owner's to decide. The
owner decided them on 19 December. Two of the answers start work that is not finished. Nothing was run
on a device for them. The one device figure quoted below was already on file.

### Licensing

Taken as the notes suggest: `Apache-2.0 OR GPL-2.0-or-later`, the dual licence ZeroFG uses, for the
project's own source in both repositories.

- The statement is [LICENSE.md](../../LICENSE.md) here, and `LICENSE.md` at the top of the ZeroSR
  repository. Each has the two texts beside it, under `LICENSES`.
- It covers source files, scripts and the text of the documentation. `motion_pair.h` in the ZeroSR
  repository is among them, so a producer on your side can write the record under the same terms.
- It leaves three things out for now: the model weights and anything made from them, the pictures, and
  the release downloads. Each set of weights keeps the notice beside it. Their terms are the part still
  to settle together.
- Lines that our patch files quote from DroidDeck stay under DroidDeck's GPL-3.0. Either licence lets our
  own lines be combined with it.
- It grants nothing in SDKs, drivers or vendor libraries, and says nothing about a binary built with them.
- If a wording should change, say so in the notes.

### Other sizes

The owner chose a fit stage on the GPU, in the host integration beside `libzfn`. Answer 2 above
describes how it is used.

- The stage fits the game's frame into the 720 or the 1080 canvas before the worker sees it, and maps the
  generated frame back to the game's size. The engine, its tables and the two worker sizes stay as they
  are. Generation stays on the NPU: the GPU resizes and generates nothing.
- The stage is written, on a branch on a development host, with padding, scaling and an automatic choice
  between them. It is off by default, and with it off other sizes pass real frames through as before. On
  19 December a local diagnostic build carried it on the Thor (below). *Since then it has come into this
  repository:* [`neuron_fit.h`](thor-npu/ideas/jitter_trial/compositor/neuron_fit.h), with its
  [settings and checks](thor-npu/ideas/jitter_trial/native_tests/README.md#neuron-sizes).
- The automatic choice is provisional. It is built from your table.
  - A frame that fits the 720 canvas and covers at least half of it is padded: 1280 × 640.
  - A smaller frame is scaled up on the 720 canvas: 640 × 480 at ×1.5.
  - A frame that fits only the 1080 canvas is padded and never scaled up. A larger frame is scaled down.
  - Against your table: it scales Katamari, which gained 0.3 to 0.4 dB that way on the 720 canvas. It pads
    1280 × 640, where scaling up into 1080 cost 0.5 to 1.0 dB on Arkham City and gained 0.20 dB on Rayman.
  - The half-canvas threshold rests on those rows alone, and any value between 34 % and 88 % separates
    them. Scaling up by more than the ×1.5 you measured is allowed up to ×4 and has no measurement
    behind it.
- The border repeats the edge, as your testbed's padding does.
- It is checked on a host, and since 19 December once on the Thor (the last point of this answer). On the
  host:
  - A geometry test checks a table of 41 rows and a sweep of 46,858 accepted plans.
  - A software Vulkan driver (Lavapipe) runs the fit and the map-back in 15 cases with validation on. On
    a synthetic picture, padded frames come back exactly. Scaled frames come back within 2 levels of 255
    at ×1.5, ×1.2 and ×0.8 and within 4 at ×0.5, with a mean error under 0.3 levels. The picture is
    synthetic, so this checks alignment and rounding, not the detail a real picture loses to scaling.
  - The existing queue test prints the same lines with and without the change, so the two native sizes
    take the path they took before.
- Two things only a device can show: what the fit and the map-back cost on the GPU in the real backend
  path, and whether a filtered blit into the worker's imported linear image works on the Turnip driver. A
  second route through an ordinary image is built in case it does not.
- **On the Thor, 19 December, 17:28 to 17:59 UTC**, in Gloomwood, on a local diagnostic build that is not
  shared. DroidDeck's game size was set to 1280 × 720, 1280 × 640 and 640 × 480 in turn.
  - The second route, through an ordinary image, worked at both new sizes. Every pixel of the game's
    picture in the worker's input was non-black: 819,200 of 819,200 at 1280 × 640 (padded) and 691,200 of
    691,200 at 640 × 480 (scaled ×1.5 to 960 × 720). The edge fill around it was intact, and 120 pairs ran.
  - Its GPU cost, against 1280 × 720 with the fit off (168 µs to bring the frame in, 80 µs to bring the
    generated frame back): +53 µs and +45 µs at 1280 × 640, and −1 µs and +24 µs at 640 × 480.
  - The direct route, the filtered blit into the imported linear image, is not judged. At both sizes its
    check saw a black picture while the panel showed a normal one. In each launch it also ran first, when
    the session's first re-open took 18 to 19 s, so this run cannot tell the route apart from a first
    activation. The next run takes the two routes in both orders.
  - Neither size is 16:9. On 10 December, at two other sizes that are not 16:9, DroidDeck showed about 104
    of 120 images per second with frame generation on, and the cause was not proven. This run did not look
    at that.
- ZeroSR has its own size gates. They are a later step.

### The shared motion record on the NPU

We are open to it, and the owner said to go ahead with a trial on the NPU.

- The format stays `motion_pair.h`: one 7,392-byte record per real pair. A producer on your GPU side can
  write it as it is. If your dense flow needs a field the record lacks, say which before either side
  changes the format.
- Two things are on file, and neither is a device result.
  - A desktop replay of the consumer, in the ZeroSR repository: `tools/diagnostics/README.md` under
    "Shared motion". Across 24 controlled camera rolls, Lines 3 scored 34.282 dB with the shared record
    and 34.272 dB with its own search, and the difference ran from −0.070 to +0.192 dB by route. The
    same page notes a smooth turn where the shared result lost 4.31 dB.
  - A simulator timing of the producer, in this repository:
    [bench/resident/adaptive/stack](../../bench/resident/adaptive/stack/README.md), "Mode 63 timing".
    The estimator can export the record before it draws any intermediate frame. On the v73 simulator,
    one 720p camera roll with four workers, the record was ready after 5.53 million cycles of a pair
    that took 12.50 million at ×3 and 15.01 million at ×4. Switching the export on changed the total by
    +0.74 % and +0.55 %. That page says the timing leaves out the consumer, the notification, visibility
    to another processor and presentation.
- What is missing for a device, by the same page: a completion signal after the memory is visible, an
  identifier for each pair, and a fence before a slot is reused. A consumer that waits for the whole
  batch loses the saving. ZeroSR has not run against a live record.
- State on 19 December: the trial is defined, the producer half is built and proven on a host, and the
  trial as first posed turned out not to fit the device stack. Later that day the producer half ran on the
  Thor once, on a synthetic picture (the last point of this answer).
- **Why it does not fit, read in the code.**
  - The upscaler in the device compositor has no motion search. Its temporal part is a change map over
    same-phase pairs of the jittered history, with one global camera gate, and its history taps are
    offset only by the known jitter ([jitter_sr.frag](thor-npu/ideas/jitter_trial/compositor/jitter_sr.frag)).
    A displacement record has no search to replace there. The consumer in the desktop replay above is a
    different upscaler, one that searches.
  - With ZeroSR on, the compositor reconstructs first and Neuron+ generates from the two reconstructed
    1920 × 1080 frames. The record is defined at 1280 × 720 only. The 1080 worker draws band by band and
    decides a cut last, so it has no early point to publish from.
  - So sharing on the device needs frame generation to run first, on the game's 1280 × 720 frames, and a
    consumer that uses the record. On 19 December the owner kept reconstruction first for now. The order
    is to be looked at again if a timing run on the Thor shows that the 1080 worker does not fit on moving
    content. That run is asked for and not scheduled.
  - By our reading of today's resolve, the one use that skips work without changing what the resolve
    does is to skip its motion and camera passes on a pair the record marks as camera motion. The room
    for that on file is about 0.36 ms per real frame at most, and only on such pairs: 595 µs for the three shader
    passes under camera motion against 235 µs for the spatial control, 720p input on the Thor
    ([resolve_tests](thor-npu/ideas/jitter_trial/resolve_tests/README.md)). That gap also holds the
    resolve's own extra work.
- **What is built.** This was on a branch on a development host. *Since then the publisher has come into
  this repository* ([`publish.h`](thor-npu/zerofg/bench/resident/adaptive/stack/publish.h)); see the
  [shared motion bench](BUILDING.md#shared-motion-bench).
  - The 720 worker has one new call, `publish`, last in the interface, so the existing calls keep their
    numbers. A host arms a small shared slot with it. The worker then writes the pair's record into the
    slot after the cut decision and before it draws. Unarmed is the default. The 1080 worker refuses.
  - The slot carries an identity without any checksum of a frame: a tag from the host, a count of
    sequences, the pair's slot and its two plane numbers. A sequence word is odd while the record is
    being written, so a reader can tell a record that is not whole. The reader never waits.
  - Host proof, with the real worker source and stand-ins for the DSP services, on ten synthetic frames.
    At 720p the worker before the change, the new worker unarmed and the new worker armed write the same
    bytes to every output in 30 cases. In the 29 of them at modes 61 and later, the published records
    equal what `neuron_motion.cpp` computes for the same frames. For mode 69 they equal that tool's own
    file byte for byte. Mode 60 publishes nothing. The tool's mode list ends at 69, so mode 70 is
    compared in process. At 1080p the new worker refuses to arm and writes the same bytes as the worker
    before the change, in 11 cases.
  - It was compiled and linked for v73 on a development host. On 19 December a build of it ran on the Thor's
    DSP (the last point of this answer). It has not run in the simulator.
- **One new simulator reading**, of the lab producer in
  [the stack folder](../../bench/resident/adaptive/stack/README.md) at mode 70, which the files there
  lack. v73 timing model, three pairs in four settings, each with the export on twice and off twice.
  These are cycles of a model, with no FastRPC in it.
  - The record was available after 25 % of the pair's cycles on a 12-pixel shift at ×2, after 42 % on a
    rotation at ×3 and 35 % at ×4, and after 33 % on a pitch turn at ×4.
  - Packing and cleaning took 0.26 % to 0.70 % of the pair.
  - On the rotation and the pitch turn the simulated HVX record differed from the host's in one value by
    one sixteenth of a pixel. On the shift the two were equal. So a record from HVX code and one from a
    desktop adapter are not byte-equal on camera pairs.
- **What "pays" means**, fixed before any device value exists.
  - Producer: publishing adds at most 1.0 % to the worker's total ticks and at most 100 µs. On moving
    pairs the record is complete with at least half of the pair's time still ahead. The host reads a
    whole record for at least 99 % of pairs and never one for another pair. The generated pictures are
    the same with and without.
  - Consumer, once one exists: it saves at least 100 µs per real frame after the producer's cost, and the
    picture is not worse by more than 0.05 dB on average or 0.5 dB on any clip of a replay with
    references.
- **On the Thor, 19 December, 21:27 to 21:32 UTC: the producer half pays** by the producer criteria above.
  - What ran: a local diagnostic build of the branch above, never shared (both workers, the daemon and the
    bench), from its own folder. There were five runs: unarmed, armed twice, unarmed again, and armed with a
    check of when the host sees the record.
  - Each run was this repository's bench on its synthetic picture shifted by 8 and 16 pixels, with 500 pairs
    a row, six 720p rows and six 1080p rows. No game ran.
  - Cost: in the five 720p rows at modes 64, 69 and 70, arming added 0.33 % to 0.50 % to the worker's total
    ticks. Writing the record took 190 or 191 ticks at 19.2 MHz, about 10 µs. The two unarmed runs were
    within 0.19 % of each other.
  - Lead: every pair moved. The record was whole after 42 % of the worker's call at ×2, 31 % at ×3 and 25 %
    at ×4.
  - Integrity: in both armed runs and all five rows, the host read a whole record for 504 of 504 pairs and
    never one for another pair.
  - Visibility: the host saw each record before the worker's call returned, 504 of 504 in each row, with a
    median of 1.40 ms early at ×2, 2.24 ms at ×3 and 2.94 ms at ×4.
  - Pictures: the bench's two numbers per row, non-zero pixels and the mean difference, were the same in all
    four runs and all 12 rows. That is a coarse check of one picture per row, because the numbers are also
    equal across the four modes at ×2. The host proof above is the byte-level check.
  - The 1080 worker refused to arm in every session, as designed.
  - For scale, unarmed at 720p ×2 mode 70: a median of 2.21 ms of worker ticks a call. The bench's median for
    the whole call was 2.60 ms at 720p and 5.13 ms at 1080p.
  - Not shown: game content, a consumer, and whether the record from HVX equals the host's. The simulator
    reading above found that they differ by one sixteenth of a pixel on camera pairs, and this run did not
    compare them.
- For your side: an upscaler whose temporal memory reads flow, as yours does, is the kind of consumer the
  record needs. Ours on the device is not one today.

## Reply to section 7 of the notes (added 19 December)

Read at `8b5de433` of the lab branch. Thank you for building from the page, and for the table by stage.

- **What your run establishes, on your side.** The v81 workers built from this repository at `3a3644c`
  run on the SM8850, the 720 one and the 1080 one, opened by a plain `adb shell` process without root.
  [BUILDING.md](BUILDING.md) and known issue 4 of the [status note](README.md) now say so and name your
  section as the source. Nothing of ours has run on v81.
- **The tick rate.** No stage sum above `owner_ns` in eight runs, with the six stages at 90 % of the
  owner's call, is the first evidence on v81 of any kind. BUILDING.md cites it as you put it: not
  contradicted, not proven.
- **The reload count** is settled by your description: six windows of 16 pairs, one sequence each, 90
  reloads in 96 calls.
- **Your 7.4 ms beside answer 1's 2.463 ms.** They differ in content and in chip. Answer 1's figure is one
  still frame shifted sideways on the Thor (v73), a best case, as it says there. Yours is a game clip in
  which every window moves, on v81. We have no figure for moving game content at 720p on the Thor to set
  beside yours.
- **The 0.15 ms of search and 0.07 ms of planning** between the Zero-Lab-01 worker and the current
  source: we have not traced which change accounts for them.

## Reply to sections 8 through 11

These answers cover the lab notes at `1b91da684` and the proposed upscaler API at `93817a58`.

### 8. Jitter and the picture it belongs to

Yes, your units, sign and RGSS4 order agree with our [ledger](thor-npu/ideas/jitter_trial/jitter_shm.h)
and [layer](thor-npu/ideas/jitter_trial/jitter_trial_layer.c). The signed components run from −7 to +7
in sixteenths of an input pixel, positive right and down in the framebuffer. RGSS4 cycles through
`(-2,-6) (6,-2) (-6,2) (2,6)`. Adding the shift at the sample lookup is correct. Apply the viewport
convention once. A second Y flip at the consumer would undo it.

Keep the offset attached to the real input image. If that association is lost, use zero for the
spatial pass and reset temporal history. A ledger sequence or queue receipt alone cannot prove
which image the compositor displayed.

### 9. Comparing the GPU rule

The spatial pass gives us a useful first comparison. We would start with the same input and crop
at slider 0 and 0.25, include a thin moving edge and stationary text, and measure the extra blit
separately. The Adreno 840 numbers in your notes are specific to that test. We have no matching
Thor timing. The temporal comparison also needs the motion field and jitter from the same pair.

### 10. The SM8850 phone test

Both **Zero 02** attempts exited with code 1 before the app confirmed
the 720p to 1080p residual layout. The [Zero 02 check](../droiddeck/compositor/zero_check.cpp)
tests fixed SR input before opening Neuron+, regardless of the saved profile.
The [old message](../droiddeck/ui/Phone.kt) groups several failures together.
The shell HVX results and permission denials do not explain the in-app failure.

The [Zero 03 release](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-03)
reports the last recognized SR startup step. With no game open, run
**Zero Lab → Checks → Test NPU SR + Neuron+**, then **Copy test report**.
SM8850 confirmation is still pending.

[Zero 04](thor-npu/ideas/jitter_trial/suite/droiddeck/phone/README.md#zero-04-independent-checks)
adds separate checks for SR, 720p generation and 1080p generation.
A completed step identifies progress. It cannot establish why the next step failed.

### 11. Upscaler integration

The separate spatial API fits an isolated trial. Three details matter for integration.

- The DroidDeck builds still use a pinned ZeroFG interface. The new branch removes the RC7 mode
  and extends `Image`. Keep the upscaler independently buildable or provide an adapter so existing
  hosts can migrate deliberately. Rebuild both sides when changing the image layout.
- `GeneratedJitter` returns floats while `Image` accepts integer sixteenths. At phase 1/3 between
  −2 and +6, the result is +2/3 of a sixteenth. An integer assignment truncates it to zero.
  Preserve the fractional offset through sampling where possible, or define nearest rounding once
  at the final conversion, including negative ties.
- `Resize` accepts dimensions through 16384. In `sr_out.comp`, the signed numerator can overflow
  before division. On an 8192×32 to 12288×48 horizontal ramp, the right edge wrapped back to dark.
  Splitting off the whole part of `outputIndex * inputSize / outputSize` before converting the
  remainder to sixteenths fixed the wrap locally. A four-frame RGSS4 check on software Vulkan
  went from 8.762 to 69.459 dB on this synthetic ramp. Direct, letterboxed and blit outputs agreed
  after the fix. The correction landed in ZeroFG-DEV commit `6b15c94`.
  This checks coordinate arithmetic only.
