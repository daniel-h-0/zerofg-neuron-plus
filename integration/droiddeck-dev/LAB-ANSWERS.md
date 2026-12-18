# Answers to the lab questions of 17 December

These answer the three factual questions in the lab notes of 17 December
(`docs/NOTES_FOR_FISH_2026-12-17.md` in the lab repository). Each answer comes from the code or from a
record on file. Nothing was measured anew for this page. Three further points in the notes are decisions
for the repository owner; they are listed at the end and not answered here.

## 1. What does mode 70 cost per pair at 720p ×2 on the Thor, frame generation only?

**One figure exists, and it is a best case: 2.463 ms median, 2.710 ms at the 90th percentile.**

It was logged on 16 December from
[neuron_fg_bench.cpp](thor-npu/ideas/jitter_trial/neuron_fg/neuron_fg_bench.cpp). What it covers:

- the wall time of `zfn_generate` in the client, for one midpoint per pair
- 1280 × 720, mode 70, four workers, corner 1, plain `zfn_open` (the worker keeps its VTCM for the session)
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
still), in chip and in the worker binary. The Thor run did not log the worker's counters, so its reload
count cannot be set beside your 90 in 96. The records in the table differ from both in a further way: they
open with the per-pair cache policy (`ZFN_CACHE_PAIR`), which gives the VTCM back after every pair so that
ZeroSR can use it in between.

**To split a pair's cost on your phone:** the source in this folder adds an optional timing read,
`zfn_last_timing` ([timing.h](thor-npu/zerofg/bench/resident/present/link/timing.h)). After a successful
`zfn_generate` it returns the round trip, the owner's time and six stage times measured on the DSP: input,
preparation, search, planning, drawing and flush. The stage times exclude the VTCM acquisition and release.

To get it, prepare the tree with the three steps under "Applying the engine patch" in the [README](README.md):
the earlier patch, this folder's patch, then the new files, which include `timing.h` and `timing.hpp`. Then run
`bash build_inline.sh "$out" timing` with the NDK, and build client, owner and worker from that same tree. The
host tests pass on that tree. The NDK and Hexagon builds have not been made from this repository, and the
timing read has not been run on SM8850.

## 2. Is there a supported way to feed frames that are not 16:9?

**No. The host has to supply 1280 × 720 or 1920 × 1080.**

- The client accepts exactly those two sizes: `Geometry::supported` in
  [bench/resident/planes.hpp](../../bench/resident/planes.hpp). `zfn_open` returns `ZFN_INVALID` for anything
  else. Each height has its own compiled worker.
- Neither the engine nor the DroidDeck backend pads, crops or scales. For any other size the DroidDeck backend
  shows the real frames and generates nothing. Its log line reads
  `geometry WxH unsupported (Neuron+ supports 1280x720 and 1920x1080); passing through real frames`
  ([framegen_neuron.cpp](thor-npu/ideas/jitter_trial/compositor/framegen_neuron.cpp), line 821).
- So a host with letterboxed or cropped captures pads or scales them to one of the two sizes itself. What
  fixed bars do to the motion estimate and to the picture near their edges has not been tested.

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

ZeroSR (HTP). The worker sets a QNN performance configuration when it creates its HTP device
([zsr_npud.cpp](thor-npu/ideas/jitter_trial/npu_sr/zsr_npud.cpp), line 151): DCVS off, performance mode, core
and bus at the maximum voltage corner, sleep disabled, 40 µs sleep latency and 100 µs RPC control latency. If
that is refused the worker carries on and prints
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

The same change for ZeroFG 1.3.0 at `1e4b887c`, which is what the DroidDeck builds use, is
[zerofg-1e4b887c-clean-sync.patch](thor-npu/ideas/jitter_trial/suite/droiddeck/gpu/zerofg-1e4b887c-clean-sync.patch).
It has not been proposed to the public repository.

## Open decisions, not answered here

These wait for the repository owner:

- a shared motion record between the two projects (`motion_pair.h`)
- how inputs of any size should be supported: padding in the host, or more worker sizes
- licensing of both kits
