# ZeroSR HTP build and timings

With 1280 × 720 input on Thor, the median time spent in ZeroSR's
`graphExecute` fell from **5.48 to 1.32 ms** while Neuron+ was active.
The measured paired worker time fell from 16.00 to 11.65 ms. The change
is in the compiled network. It needs no new weights, no extra GPU pass
and no change to frame ownership.

## One-cell borders

ZeroSR15 and ZeroSR20 run six 3 × 3 convolutions. Each layer needs one
extra sample on each edge of its input. Both of these QNN padding options
give the same result at that distance.

| Padding | Three samples with one extra cell on each side |
|---|---|
| Edge replication (`EDGE`) | `A A B C C` |
| Inclusive mirror (`MIRROR_SYMMETRIC`) | `A A B C C` |
| Mirror excluding the edge (`MIRROR_REFLECT`) | `B A B C B` |

The same argument applies on the vertical axis and at the corners.
Each layer receives the same input if the preceding layer produced the
same values. With a wider border, inclusive mirroring would start copying
interior samples. Padding only the first layer would also change the
network. Both are outside this build's six-layer plan check.

QAIRT 2.52 compiles the inclusive mirror into a much faster graph on this
v73 unit. We measured that difference directly. We have no operator trace
that identifies which internal compiler transformation accounts for it.

## Continuous Grid Lite on Thor

The two 3 × 3 convolutions in the runtime Grid graph also use one cell
of inclusive mirror padding. The graph reads the original source lattice
and returns eight packed feature bytes per source pixel. Only the Vulkan
decoder needs the destination footprint. Neither stage resizes the input
to a preset shape.

On 2026-12-20 the private v73 worker ran in isolation with QAIRT
2.52.0.261104. Each geometry used four fresh worker processes in
EDGE, symmetric, symmetric, EDGE order with five warmups per process.
The 60-run trial below pools 120 samples per variant per geometry.
All times are microseconds. The round trip includes input copy, socket
handoff, inference and host output copy. It excludes GPU work, concurrent
Neuron+ and gameplay.

| Source → destination | HTP median | HTP p95 | Round trip median | Round trip p95 |
|---|---:|---:|---:|---:|
| 1440×810 → 1920×1080 | 6952 → 2027.5 | 7068 → 2150 | 8381 → 3257.5 | 9164 → 4014 |
| 1536×864 → 2048×1152 | 7708.5 → 2309 | 7813 → 2412 | 9417.5 → 3818.5 | 10304 → 4617 |
| 1079×607 → 1440×900 | 3883 → 1217 | 3963 → 1313 | 4803 → 1983 | 5379 → 2607 |

A separate 24-run trial measured HTP medians of 6950 → 2017,
7703.5 → 2333 and 3880 → 1180 µs. Across both trials, each adjacent
A/B pair's last feature plane matched exactly, covering 100,750,624
bytes. Against the quantized CPU simulation, both variants had mean
absolute error 0.271–0.272 and maximum error four levels. The fixed
1280×720 → 1920×1080 control loaded the same cached model at both ends
of the 60-run trial. It returned identical cells and measured 940.5
and 949.5 µs. Continuous startup through READY took 344–436 ms.
These results apply to v73. The v81 graph passed offline compilation
and tensor metadata checks only.

To reproduce the input after one flat warmup at 128, set
`u = x % 32` and `v = y % 32`. Each linear luma byte is
`24 + (17*u + 31*v + (u*v)%103)%208`. The fixed control folds this
pattern into 2×2 cells. Only the padding constant in
`npu_sr/grid_graph.h` differed between the two arm64 workers.

| Worker | Stripped SHA-256 |
|---|---|
| EDGE | `5e2b73f9046cd1dcc7f312f5a1970666c0c6c66f8583a7a272fad4f145da2c3c` |
| MIRROR_SYMMETRIC | `22ab07acae1624335bccb977d77f58bdf56bce0c31ad078433b87906b3214d16` |

## Paired replay on Thor

AYN Thor, Hexagon v73, Adreno 740, DD-Turnip 1.7.0. The replay paced 128
F1 inputs at 60 Hz, discarded 32 warm-up pairs and measured 96. The target
was 1920 × 1080 with one midpoint per input interval. Both variants
used the same instrumented replay and workers. All input, driver, worker,
profile and library hashes matched within each comparison. The only
payload difference was the ZeroSR context. Each row used 96 of 96
source-matched corrections on both runs.

The first number in each cell uses the original kit's edge context. The
second uses symmetric padding. Times are in milliseconds.

| Input and profile | HTP median | Paired worker median | Estimated ready p95 | Over 16.67 ms |
|---|---:|---:|---:|---:|
| 720p spatial | 5.48 → 1.32 | 16.00 → 11.65 | 18.45 → 14.23 | 92 → 0 |
| 720p jitter fixture | 5.45 → 1.35 | 16.19 → 12.11 | 19.65 → 15.91 | 96 → 3 |
| 540p spatial | 3.92 → 1.01 | 14.25 → 11.32 | 16.39 → 13.81 | 3 → 0 |
| 540p jitter fixture | 3.92 → 1.00 | 14.53 → 11.62 | 17.64 → 14.89 | 52 → 0 |

- **HTP** measures the blocking QNN call inside the SR worker.
- **Paired worker** starts when the worker finishes waiting on the input
  fence and ends when Neuron+ returns. It includes waiting for SR, locking
  the session and generating the pair. The HTP interval can overlap part
  of the input work. Adding the two columns would count work twice.
- **Estimated ready** adds input recording, job queue delay and worker
  fence wait to the paired interval on each source. It omits the short gap
  between submission and job enqueue, output drawing and presentation.
  The p95 uses nearest rank. The last column counts estimates over 1/60 s.
- **Jitter fixture** uses a synthetic four-phase sequence. The F1
  source is conventional video. This checks timing with temporal work
  enabled, without establishing reconstruction quality in a jittered game.

The paced replay deliberately waits for the next source before drawing
the output. At 720p spatial, median time through the offscreen output
stayed near 19.16 ms in both runs. The earlier worker completion gives
the presenter more time to schedule a pair. A separate 720p symmetric
pilot still had five estimates over budget and a 17.01 ms p95. These
figures cannot establish 120 Hz gameplay, display latency or thermal
stability.

The explicit host-built `edge` control uses the same plan and compiler
flags as the new build. Its binary differs from the original kit's cached
graph. At 720p it ran slower than that original, with a 6.23 ms spatial
HTP median and 92/96 corrections, or 6.08 ms and 84/96 with the jitter
fixture. The main comparison above uses the faster original control.

## Output and execution checks

We compared the [F1 window](evidence/turnip/f1-window.json) beginning
at input 12, using 12 consecutive outputs per stream. Standalone SR,
paired SR and the corresponding Neuron+ midpoints at both source sizes
matched the archived edge outputs byte for byte. These are **72 RGBA
images**, including 24 midpoints. The standalone and paired real frames
cover the same source moments. The archived controls used earlier replay
binaries. This is a regression check on a short clip. It cannot predict
all content or other chips.

A second diagnostic reused the imported graph after the replay client
closed. It alternated a saved folded input, black, white and a deterministic
high-frequency pattern four times. Before each call it filled the output
with `0xc3` or `0x3c`, alternating per group. It read all 2,073,600
residual bytes after each blocking execute. All repeats matched the
first output for their input. Black and white produced neutral 128.
The two non-flat inputs had distinct fingerprints that matched across
the two graphs. The saved input stayed in worker memory.

The diagnostic created a QNN BASIC profile before importing the context
and collected eight accelerator events after eight unprofiled calls.
Attaching a detailed profile after import had failed with error 6006.
Those failed probes are excluded. Event 3004 includes accelerator resource
waits. These isolated runs had no concurrent generator load.

| Input | Unprofiled wall median, µs | Accelerator median, µs |
|---|---:|---:|
| 720p | 4875 → 781 | 4813.5 → 714.5 |
| 540p | 3355 → 490 | 3283.5 → 418.5 |

The [measurement record](evidence/turnip/symmetric.json) contains the
build digests, timing pairs (median, p95), raw event durations, output
hashes and diagnostic fingerprints. A fingerprint starts at
14695981039346656037 and XORs each little-endian 64-bit word before
multiplication by 1099511628211 modulo 2⁶⁴. It is a diagnostic checksum.
The image comparisons used SHA-256 and direct byte comparisons.

## Build both contexts

Use Linux x86-64, Bash, Python 3, clang++ 18 and QAIRT 2.52.0.261104.
Set `SDK` to the QAIRT root and `KIT` to a matched input kit with
`npu_sr/zerosr15` and `npu_sr/zerosr20`. Each directory needs its
`plan.txt` and `quant.txt`. Set `MODEL` to the workspace's unmodified
`tools/thor-npu/selftest/selftest_model.cpp`. Export the three variables.
If libc++ is unpacked locally, export its library directory as
`QNN_HOST_LIBS`. Use fresh outputs for each command, from this directory.

```bash
export CXX=clang++-18
OUT=build/sr73 bash compile_sr.sh v73
OUT=build/sr73-control bash compile_sr.sh v73 edge
OUT=build/sr81 bash compile_sr.sh v81
```

The v73 target requests 4 MiB of VTCM and four HVX threads. v81 uses the
SDK defaults. The compiler checks the plans and reads back the target,
graph, tensor layout and quantization of both compiled binaries before
writing `zerosr15_opt3.ctx`, `zerosr20_opt3.ctx` and `sr-build.json`.
Compare the receipt against the measured build before attributing these
timings to another artifact. Keep the two contexts together under the
matching target's `npu_sr/ctx/` in a fresh kit. Preserve training notices.
The compiler itself never replaces a kit, starts an NPU or changes a
running worker.

Two clean v73 builds matched the measured symmetric graphs byte for byte.
The phone build (`droiddeck/phone/compile.sh`) uses the same compiler for
v81. Set `SR_BORDER=edge` for its control build. That reproduced both
contexts from the previous v81 build recipe. The full phone build and
standalone v81 compilation agreed on both symmetric contexts. **v81 has only
been cross-compiled.** Run the in-app worker test on the target phone to
check graph import and execution before measuring gameplay.

Run `python3 -B ../native_tests/sr_context_test.py` from the workspace
suite directory to check the build and evidence logic without an SDK or
device.
