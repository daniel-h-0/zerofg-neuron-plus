# Protecting narrow HUD strokes on Neuron+ ×2

This page is the offline study of 17 December 2026. The rule later ran on the HVX worker: the [full-frame pass was rejected](worker/THOR.md), and a [selective variant](worker/sparse/HARDWARE.md) stays experimental.

## Integration handoff

**Keep this opt-in for device evaluation.** [five.h](five.h) and
[stroke.h](stroke.h) are the complete candidate. They require no weights,
GPU work, readback, new RPC field or extra real-frame delay. The rest of
this directory is an offline experiment. The base renderer, mode 70, its
flags and the compositor are unchanged.

The positive result is local. On the [joined compass test](../README.md)
the rule recovered some lettering while leaving the surrounding motion
largely alone. The benefit is modest with the actual hybrid reconstruction.
The extra full-frame work is substantial for such a small number of edits.
Qualify cost and visible benefit together before considering a default.

### Narrowest worker experiment

1. In an experimental worker build, allocate a zero-initialized, 128-byte
   aligned `five::State` per real stream in ordinary DSP memory. Allocate a
   separate aligned `five::Scratch` for each worker using it. Both are private.
   Keep the history out of VTCM. The state includes 2,073,600 bytes of pixel
   history and one cache line of metadata. Scratch is 40,320 bytes per HVX
   worker. Neither belongs on the worker stack.
2. For the single 1/2 output of mode 70, after all drawing and overlay jobs
   finish and before publishing or cleaning the output, call
   `five::apply(state, scratch, A, B, M, first, breakStream)` once. Supply
   three disjoint, 128-byte aligned, tightly packed 1920×1080 RGBA8 buffers
   with opaque alpha. A and B are the resolved endpoints, M the existing
   writable midpoint. Keep both endpoints live through the call. Do not
   pass a ring index for `first`. Use A's monotonic real sequence number,
   consecutive across pairs. The caller guarantees the buffer sizes and
   non-overlap. Use it only at ×2 and only with this phase and format.
3. Invalidate `state.valid` on unsupported or failed work, dropped pairs,
   sequence reuse, discontinuous phase history, stream restart or mode change.
   For a cut pass `breakStream=true` or invalidate and skip. A false return
   leaves M untouched. A new chain collects evidence immediately and edits
   nothing for its first three pairs. Generated images never become history.
   Concurrent pairs must not share mutable state.
4. For parallel qualification, partition rows **[4,1076)** once among workers
   with `five::band`, using the same continuity decision as `apply` for every
   band. Scratch must be exclusive. The three-row halo reads only A/B.
   Advance the pair identity once after the completion barrier. A partially
   executed pass requires discarding that output and invalidating history.
   The single-call adapter is the measured path. The parallel option has
   no end-to-end timing yet.

The next live test should interleave disabled and enabled runs on identical
inputs. Compare corrected pixels, missed due times, real pair p50/p95, memory
pressure and power, reporting restart and warm costs separately. Keep FG on
the NPU throughout. A slow result would favor fusing the test into the existing
band renderer before attempting broad use.

## Decision rule

For each real pair, require every RGB channel to agree within 24 levels.
Look three pixels to each side along either axis. In green, the center in
both frames must be at least 48 levels brighter than **all** four side
samples, or at least 48 darker. Store those two polarity bits per pair.
The same polarity must survive four consecutive pairs, hence five real
frames. If the generated center has lost at least 32 levels toward the
background relative to both endpoints, use their rounded average at that
pixel only. The outer four pixels are excluded on all sides.

These thresholds are development choices. The final rule was selected on
the forward compass scene and a 31-pair F1 window starting at 140 seconds.
It was fixed before scoring the held-out windows, moving text and
no-HUD controls. The reverse compass is a direction check on shared content.
Similar colors, repeated motion, a slow drift below a pixel and color-only
lettering remain risks. The rule tests persistence and has no object identity information.

## Measurements

Mean absolute RGB error, in 8-bit levels. Lower is better. Each compass row
covers four 4.25 px intervals, 668 strong pixels of an OpenMW-derived opacity
proxy. The surrounding 2,366 pixels are scored separately. The 1080p
control uses clean even times. The other paths reconstruct 720p to 1080p.
All odd times stay hidden from both detectors and both renderers.

| Input | Forward ink | Reverse ink | Forward surroundings | Reverse surroundings |
| --- | ---: | ---: | ---: | ---: |
| Clean 1080p | 18.360 → 11.058 | 20.474 → 13.011 | 20.816 → 20.745 | 21.081 → 21.028 |
| Spatial Grid Lite | 50.831 → 39.454 | 50.018 → 39.855 | 24.056 → 24.006 | 23.979 → 23.901 |
| Hybrid RGSS4 | 57.015 → 55.166 | 59.578 → 57.052 | 23.566 → 23.566 | 23.768 → 23.768 |

The cross resolve gave the same pan results as hybrid. All six reconstructed
baseline streams reproduced the earlier midpoint hashes. At 0.75 px the
hybrid compass barely moved (19.578 → 19.578 and 20.598 → 20.575).
Stationary ink was unchanged. Slow reverse spatial motion did have **11
new severe pixels and 9 fixed** in the full images. No blanket quality gain
is established.

### Held-out checks

The F1 windows come from a local nominal 120 Hz 4K HEVC recording. Seek to
165 s and discard 34 decoded pictures, then independently seek to 512 s and
discard 31. Use the following 25 pictures of each, area resized to 1080p.
The offsets were chosen using adjacent source luma variation alone. Other
sampled intervals included near-duplicates or uneven cadence. The retained
windows have sampled adjacent RGB differences of 6.95–8.54 and 7.42–8.20.
This does not establish exact game timing or an absence of compression.
For spatial, bilinearly resize the even pictures to 720p before Grid Lite.
No fabricated jitter metadata enters the video test.

| 12 pairs each | MAE before → after | Better / tied / worse | Severe fixed / new | Worst 32×32 increase |
| --- | ---: | ---: | ---: | ---: |
| 165 s, direct | 3.541905 → 3.541410 | 9 / 3 / 0 | 91 / 1 | 0.063 |
| 512 s, direct | 3.985906 → 3.983822 | 9 / 3 / 0 | 310 / 7 | 0.146 |
| 165 s, spatial | 4.279029 → 4.278749 | 8 / 4 / 0 | 56 / 0 | 0 |
| 512 s, spatial | 4.962739 → 4.961934 | 9 / 3 / 0 | 134 / 0 | 0 |

A severe pixel has at least one channel off by 64 or more. A patch score
uses the signed change in total absolute error over 3,072 channel samples,
zero padding the bottom edge. The direct inputs changed only 516 pixels
across 24 pictures and spatial changed 234. Of those 516, 352 were in the
central 1120×720 area. F1 has no HUD labels here, so these scores measure
general image impact. The two processing paths share footage.

* The animated control changes four-digit counters on alternating sides of
  the half step, including rollover. It scrolls lettering at 3 and 6 pixels
  per interval against a moving world with separate fixed dark text. Across
  both directions, four input paths and 12 pairs each, **all 74 edits**
  were inside the fixed text rectangle. No edits occurred in the scrolling
  or counter regions. The two hybrid variants made no edits at all.
  For direct 1080p, 17 severe errors were fixed and 7 introduced.
* All 48 analytic HUD-free side-scroll midpoints (±0.5 and ±4.25 px)
  were untouched. The controls cover only these speeds and patterns.

### Why the candidate skips the network

The run4 reference from the original Thor workbench
(`tools/thor-npu/zerofg/bench/hardware/hud.py`, outside this export)
computes a recurrent quarter-resolution BacterIA response from the same
endpoint pair. We initialized its four hidden channels to 128 and evaluated every real pair,
using its integer convolutions and tanh feedback. We tested both the raw
sigmoid and the pre-existing bias/deadband lookup, bilinear mask sampling,
exponential RGB agreement and interpolation toward the endpoint mean.
A separate experiment required raw confidence ≥128 before allowing a stroke
correction. The network weights stay external. None of these comparisons
used live HTP execution or the game's HUD labels.

| 140 s development, 31 direct pairs | MAE | Severe fixed / new |
| --- | ---: | ---: |
| Mode 70 | 5.533783 | — |
| Raw BacterIA | 5.700668 | 13,416 / 43,624 |
| Biased BacterIA | 5.558801 | 6,738 / 10,922 |
| Two real frames, ridge test only | 5.543370 | 4,195 / 10,567 |
| Three real frames plus raw confidence | 5.529260 | 3,404 / 1,385 |
| Four real frames | 5.527559 | 3,171 / 262 |
| Five real frames | 5.527466 | 2,976 / 21 |

Raw BacterIA did help on the clean gentle pan (3.536 → 3.380 whole
image), but regressed both held-out F1 windows on all 24 midpoints.
The biased version regressed 22. Longer support reduced false edits while
giving up some corrections. There was little additional benefit from
also testing an adjacent stroke. The measurements concern this renderer
and these mask policies only.

## Cost and checks

* The v73 timing simulator ran one serial HVX worker on a deterministic
  1080p stress pattern under SDK 6.4.0.2, tools 19.0.04. The seeded pair
  took 7,335,918 simulated core cycles. The discontinuous pass (no output
  processing) took 4,169,519. Four following passes took 7,336,682,
  7,337,445, 7,337,430 and 7,336,490. The repeated buffers stress the
  implementation and do not reproduce a game's memory traffic. No device
  milliseconds, concurrent-worker speedup or frame rate can be inferred.
* Across seeded, reset and sustained passes, all 32 rolling word signatures
  per buffer matched the host for both output and history. The check folds
  every byte, with possible hash collisions. The simulator printed a
  semaphore-destruction warning on unloading after the passes. Its main
  returned zero and the comparison passed. No cleanup behavior was tested
  on hardware.
* The standalone scalar adapter on Windows (Clang 23.1.7, single worker)
  took 10.03 ms median and 13.22 ms p95 across 96 offline calls including
  the Python call boundary, excluding copies and reconstruction. This is
  one run under concurrent host load. All 96 outputs matched the diagnostic
  selector byte for byte. The host also checked gap and reset behavior,
  both stroke polarities, RGB veto, alias rejection and the partial last
  patch. The offline diagnostic's own `host_ms` times a different pass
  that builds multiple flags. Use `adapter_ms` for the isolated adapter.
* Sparse edits still require scanning the full frame. The separate HVX
  pass reads A/B during classification, reads M and revisits A/B during
  painting, and updates one byte of history per pixel. At 1080p those
  logical reads and history writes total roughly 45 MB before conditional
  output stores, halo duplication and cache effects. This is the main cost
  to address if a live benchmark misses budget.

## Reproduce locally

Use the [joined lab](../README.md) prerequisites and pinned shader builds.
Supply the packed run4 V2 header with SHA-256
`d2f8a8f759757adc25c7cb26e91e6191e44cbd858e04b632a43140e86ff39bd6`
and the local native glyphs, FFmpeg, Pillow and NumPy. Use `$joined` for
the original combined JSON, `$renderer` for its scalar executable, `$raw`
for the 140 s RGBA8 reference, `$video` for the full source, `$weights`
for the header and `$z` for a new empty scratch directory. Use the same
`$bin`, `$glyphs` and `$python` as the parent lab. Run from the workspace
root. On Linux build the host libraries with `-fPIC -shared` and change
their extensions consistently.

```powershell
$p = "tools/thor-npu/zerofg/bench/resident/adaptive/joined/protect"
clang++ -std=c++17 -O3 -Wall -Wextra -Werror -shared "$p/host.cpp" -o "$z/profile.dll"
clang++ -std=c++17 -O3 -Wall -Wextra -Werror -shared "$p/verify.cpp" -o "$z/adapter.dll"
& $python -B "$p/check.py" "$z/profile.dll" "$z/adapter.dll"
$inFiles = @($renderer, "$z/profile.dll")
$lab = @("--glyphs",$glyphs,"--resolve","$bin/phase.exe","--cross","$bin/cross/phase.exe","--vertex","$bin/triangle.spv")
& $python -B "$p/study.py" @inFiles "$z/reference.json" @lab --sources native hybrid cross spatial
& $python -B "$p/study.py" @inFiles "$z/pilot.json" @lab --directions 1 --sources native hybrid --weights $weights
& $python -B "$p/moving.py" @inFiles "$z/moving.json" @lab --sources native hybrid spatial cross
& $python -B "$p/controls.py" @inFiles "$z/dev.json" --clip $raw --weights $weights
& $python -B "$p/controls.py" @inFiles "$z/held.json" --clip $video --weights $weights
& $python -B "$p/verify.py" @inFiles "$z/verify.json" @lab --adapter "$z/adapter.dll" --clip $video
& $python -B "$p/report.py" "$z/reference.json" --group pan --variants five --regions compass_ink compass_halo
& $python -B "$p/audit.py" $joined "$z/reference.json" "$z/moving.json" "$z/held.json" "$z/verify.json"
```

Under Linux/WSL run `bash "$p/simulate.sh" "$sdk" "$scratch_parent"` with
the SDK root and a writable directory. It creates one temporary child and
removes it on exit. The binaries, video, model and per-run reports stay local.
Only small JSON reports and host libraries need be retained. The direct
held-out input SHA-256 prefixes are `18720294de40981b` and `30cbe8319ebc5447`.
The diagnostic library for the frozen rule was
`638e278856360c905a5c9ae25bf3a6a4a27ecbd68c7c8d4aadf4b4540043c4f5`.
The development network and initial short-history tests preceded the two
longer-history ablations. The shared columns on the development F1 input
reproduced exactly. Rebuilding locally may change executable hashes.
