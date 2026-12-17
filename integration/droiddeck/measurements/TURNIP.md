# Turnip replay on AYN Thor

**17 December 2026 UTC · 1280×720 → 1920×1080 · one midpoint per pair**

Use **Neuron Light** for the most headroom or **Neuron** for Grid Lite detail.
Both generate frames on Hexagon. Choose **Paired** for experiments that move
the spatial CNN onto Hexagon as well. It can sustain a short 60 Hz input
replay on this Thor, with one additional input interval of latency. It needs
paced input. An unconstrained producer can starve the spatial path completely.

These are measurements on the Adreno 740 and Hexagon v73. The test ends
at readback of the real picture and midpoint. A display would need to present
those pictures 8.33 ms apart. The test has no Android display, game workload,
input devices, Wayland buffer acquisition or presenter.

## Source alignment

The spatial network produces a luma correction for one specific input. A
result can be recent and still belong to the wrong edge on a moving car.
On the [earlier compositor](evidence/turnip/baseline.txt), all 64 measured
resolves used a correction from two inputs earlier.

The paired queue now handles three real pictures at once.

| Operation during input C | Picture |
|---|---|
| Copy into history, record the luma fold | C |
| Select the color, phase, motion window, camera gate and matching correction | B |
| Send reconstructed B to Neuron+ and retain it for display | B |
| Wait for the submitted input fence on a worker, then run HTP | C |
| Unpack the correction into a private staging slot while HVX runs | C |
| Generate the midpoint | A → B |

The ninth history image holds C while B still needs eight samples. At 60 Hz,
B is already 16.67 ms old when input C arrives. That delay is **in addition**
to processing and presentation. A repeat keeps the same history position.
A discontinuity restarts the sequence. The first picture can appear twice
during priming. The generator skips duplicates and nonadjacent sources.

Each queued fold has a ticket and capture time. Only a matching, completed
result younger than 100 ms can be applied. A missing correction leaves the
temporal and base spatial resolve intact. A failed generation gets no
midpoint. Neither operation silently switches to a GPU estimator.
The ticket covers compositor input through reconstruction. The association
between the game's phase record and the arriving Wayland surface is still
inferred from the phase ledger.

The HTP client can request tiled output through a reserved protocol field.
When the service acknowledges the layout, the worker releases the DSP lock
after inference and unpacks directly into the transfer buffer. Old clients
and daemons can still exchange linear rows. This overlaps CPU work with HVX.
The HTP and HVX calls still take turns on Hexagon. The compositor avoids
the per-input device idle, keeps the input fence, and still waits before
resource destruction. A nonblocking fence check protects TAA probe reads.

## Serial cost on Turnip 1.7.0

Same 32-input F1 loop from 140 seconds, same four-worker mode 70, no
injected offsets, one input in flight. All times in milliseconds. The
baseline used 16 warm-up inputs and the revision used 32. These were
separate runs with normal device clocks.

| Revision | Pairs | Record median | Pair median | Pair p95 | Queue drains during sampling |
|---|---:|---:|---:|---:|---:|
| Previous compositor | 64 | 10.69 | 28.21 | 31.08 | 64 |
| [Fenced and aligned](evidence/turnip/stress-1.7.0-npu.txt) | 256 | 0.30 | 18.55 | 19.69 | 0 |

The previous drain itself took 0.041 ms at the median. Most of the saving
was in command recording, which previously read the host-visible fold and
copied it on the render thread. Turnip exposed CPU-cached coherent memory
on all three builds. The worker now reads that buffer directly. This
comparison combines several changes and cannot isolate each one's effect.

On the longer 128-input fixture, one-at-a-time medians were **11.04 ms**
with the residual off, **12.85 ms** with Grid Lite and **18.84 ms** paired.
Paired needs overlap to approach the 16.67 ms per-pair throughput target.

## Paced two-input queue

For each case the host read 128 real inputs from a 120 Hz SDR F1 recording,
using alternate pictures. It warmed up on 32 and measured the next 96
without a loop boundary. It admitted inputs on a 60 Hz clock, queued a
second input before collecting the first, and read both 1080p outputs
back from Vulkan. Pair interval is the gap between consecutive readback
completions. The due column measures scheduled input time to readback,
including backlog. It excludes the extra B → C interval above. The
queue policy deliberately holds even a fast result until the next
submission, so use the serial tests to compare individual path costs.

| Turnip | Mesa revision | Paired corrections | Interval median | Interval p95 | Due to readback p95 | Grid Lite interval p95 | Light interval p95 |
|---|---|---:|---:|---:|---:|---:|---:|
| [1.2.0-thor](evidence/turnip/f1-1.2.0-thor-npu60j.txt) | 8f10654105 | 94/96 | 16.67 | 17.50 | 27.04 | 17.05 | 17.51 |
| [1.6.0](evidence/turnip/f1-1.6.0-npu60j.txt) | dbfb907dbf | 96/96 | 16.64 | 17.29 | 28.03 | 17.52 | 17.50 |
| [1.7.0](evidence/turnip/f1-1.7.0-npu60j.txt) | d3833b65ac | 96/96 | 16.62 | 17.67 | 22.58 | 16.96 | 17.41 |

The table uses a scripted phase ledger to exercise the motion and camera
passes. The recording has no injected jitter. These runs establish cost
and source bookkeeping only. With the ledger absent, all three builds
applied 96/96 corrections. The short windows give little evidence for a
driver ranking. The test checks the copied driver hash and requires
Vulkan to report Mesa Turnip. A failed loader attempt selected the
system driver and was excluded.

## Quality checks and overload

* **Real jitter.** Four consecutive 720p Gloomwood captures (1519–1522)
  contain actual RGSS4 offsets. We replayed them in phase order 0, 1, 2, 3
  with fresh ledger times. The detector measured 0.926 of the intended
  shift on all three spatial paths, with two positive votes each.
  [Paired](evidence/turnip/gloom-1.7.0-npu60j.txt) applied 96/96 corrections.
  Repeating this quartet does not test a moving camera or live injection.
* **Motion.** On F1 without the ledger, the saved real picture matches
  reference 30 at 30.22 dB RGB PSNR. The generated midpoint matches
  withheld reference 29 at 24.70 dB. Either neighbor scores below 20 dB
  in both checks. The two output hashes agree across all three drivers.
  Grid Lite scored 29.81 and 24.57 dB, Light 29.05 and 24.46 dB.
  This is a one-pair check for a frame slip. It cannot rank image quality.
* **Discontinuities.** After a missed correction, if less than about 7 ms
  of a 16.67 ms input period remains at the fence, the worker can skip one
  HTP request to recover. It retries on the next eligible source. On the
  [32-input loop](evidence/turnip/stress-1.7.0-npu60j.txt) mode 70 used
  250/256 corrections, with all six misses shortly after wraps. The longest
  readback interval was 25.14 ms. Mode 69 used 243/256. Keep mode 70.
* **Saturation.** With two jobs allowed and no 60 Hz pacing, the next
  resolve repeatedly arrived before HTP publication. The
  [overload test](evidence/turnip/stress-1.7.0-npuqueue.txt) produced
  256 midpoints but **0/256** corrections. The sampled pictures matched
  Light. Never infer SR coverage from the number of generated frames.
