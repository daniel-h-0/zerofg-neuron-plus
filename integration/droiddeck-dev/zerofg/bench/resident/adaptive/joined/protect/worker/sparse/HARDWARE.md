# Balanced HUD protection on Thor

**Keep the worker experimental.** For a steady pan with a fixed overlay,
B is the best low-cost candidate here. For jittered reconstruction I
would leave it off. The only saved jittered midpoint was identical
and both orders cost more. Earlier [gameplay controls](DETAIL.md) found
no edits on 340 native or filtered pairs. This run establishes a benefit
on specific synthetic lettering, with no evidence of a broad game gain.

The operator ran the [balanced v73 kit](DETAIL.md#hardware-handoff)
from `3e8c0f95` on Dec 18, 2026 UTC. A disables the guard and B enables
it. Only one byte differs in the worker. All twelve runs used the same
symmetric E909 graph, 32 real inputs per loop, 720p to 1080p and ×2.
The two Turnip paths used 1.7.0 and a one-source delay. The unpaced
probe uses its own input preparation. Each path ran A B B A. Plain
also exercised the mode 69 bypass in each run. Run IDs below are
prefixes of the local receipts in time order.

## What changed on screen

Mean absolute RGB error on a 0–255 scale, A → B. A fixed tally and a
separate changing number are present together. The tally is the one
that improved. Scores count each saved midpoint once. In each arm
the two captures matched byte for byte. Real Turnip inputs to FG
matched across arms. The unpaced probe checked the SR residual layout
and content but did not dump its real output.

| Saved midpoints | Compass ink | Fixed tally ink | Pixels better / worse | Severe fixed / new |
|---|---:|---:|---:|---:|
| Pair, first 3 from reset | 56.18 → 56.18 | 47.41 → 47.41 | 0 / 0 | 0 / 0 |
| Pair, next 5 | 54.49 → 49.77 | 43.41 → 40.31 | 353 / 5 | 265 / 0 |
| Pair, all 8 | 55.12 → 52.17 | 44.91 → 42.97 | 353 / 5 | 265 / 0 |
| Plain 70, forward 5 | 53.09 → 47.49 | 43.49 → 37.67 | 511 / 5 | 408 / 0 |
| Plain 70, return 7 | 54.33 → 46.95 | 43.59 → 36.07 | 931 / 16 | 754 / 0 |
| Plain 70, all 12 | 53.82 → 47.17 | 43.55 → 36.74 | 1,442 / 21 | 1,162 / 0 |
| Plain 69, all 12 | 50.92 → 50.92 | 40.71 → 40.71 | 0 / 0 | 0 / 0 |
| RGSS4 70, one | 53.95 → 53.95 | 42.57 → 42.57 | 0 / 0 | 0 / 0 |

The moving caption, changing digits, fence and cable had **zero edits**.
Every changed pixel was inside one of the four expanded overlay masks.
A severe error means any channel misses by at least 64. Better and worse
count changes in the sum of absolute RGB errors. The largest single-pixel
increase averaged across channels was 26.0 for pair and 28.33 for plain.
Of 3 and 27 edits on the faint outer fringes respectively, zero and one
got worse. The largest increase averaged over an aligned 32×32 patch
was 0 and 0.032. Individual regressions still matter near text.

Full-frame error barely moved, from 10.7843 to 10.7829 for pair and
10.0978 to 10.0942 for plain. The plain pass changed 729 compass and
603 tally ink pixels, respectively 9.1% and 12.2% of the available ink.
Both regions improved at every saved plain midpoint. The pan reverses
at label 32. The plain readback spans odd labels 23–45, with one sample
at 29 for RGSS4. All RGSS4 timed rows locked to phase and the capture
used correction. A single unchanged midpoint cannot show whether B was
inactive for the rest of that run.

**History matters.** The unpaced probe saved odd labels 1–15 on fresh
history. First compass changes appeared at label 7 and tally at 9.
As a separate restart check, feed the twelve plain real outputs through
the pinned scalar selector, with the A midpoints. Drop label 23 because
its preceding endpoint is absent. On labels 25–29 a fresh history leaves
A unchanged, losing 280 edits and 219 severe fixes from the continuous
run. From 31 through 45 all eight outputs match the B hardware bytes,
including 1,112 edits and 886 severe fixes. The labels score outputs
only. They never enter the selector.

**Tradeoff against the [earlier full pass](../THOR.md).** The plain
E909 control real and midpoint hashes still match. All 1,463 edits
agree exactly with a subset of that pass's 8,482. B retains 62% of its
compass error reduction and 86% on tally. It gives up 2,714 severe fixes
and avoids the two new severe errors. The earlier pass also improved
the one jittered sample. On plain, that pass added 3.18 / 3.19 ms of
owner service per call in its two comparisons. Balanced added 0.159 /
0.160 ms in this separate experiment. The runs were taken at different
times, so compare each change against its own control.

## Delivery and cost

All 16 profile logs passed 96 measured pairs each, with zero owner
reloads or losses. Each of the 12 paced logs applied 96/96 SR corrections,
with no skips including warm-up, no drains and no readbacks over two
source periods (33.33 ms). Every saved plain sequence had all 12 correction
bits set. No unpaced loop exceeded 16.67 ms.

Times are milliseconds. Owner is summed owner service divided by RPC
count, including warm-up (104 unpaced or 126 paced). The other columns
use only the 96 timed rows. The probes exclude 8 unpaced and 32 paced
warm-up iterations from the per-row log. The last two columns split
those 96 rows into the first 32 and remaining 64. Each covers whole
input cycles. There is **no cold pair timing**. The cached graph load
alone spans 6.6–13.7 ms. The four initial HTP execute / unfold readings
were 1.333 / 0.741, 1.222 / 0.744, 1.235 / 0.803 and 1.145 / 0.113 ms.

### Unpaced 3-2-70

FG measures the generation call. Loop includes SR and preparation.
Each distribution is median / nearest-rank p95. The last two columns
give FG p95 / loop p95.

| Arm and run | Owner | FG | Loop | Loop max | First 32 | Last 64 |
|---|---:|---:|---:|---:|---:|---:|
| A 6093a000 | 9.776 | 9.82 / 10.36 | 12.30 / 13.14 | 13.28 | 10.36 / 12.81 | 10.36 / 13.17 |
| B 0f2701ef | 9.915 | 9.94 / 10.54 | 12.37 / 13.24 | 16.00 | 10.74 / 13.19 | 10.48 / 13.24 |
| B df83e086 | 9.922 | 9.96 / 10.51 | 12.38 / 13.00 | 13.57 | 10.59 / 12.84 | 10.50 / 13.02 |
| A 282d544a | 9.775 | 9.83 / 10.38 | 12.27 / 12.94 | 13.11 | 10.33 / 12.97 | 10.38 / 12.73 |

Comparing the first B to the first A, then the second B to the last A,
median FG rose 0.119 / 0.134 ms and loop p95 rose 0.097 / 0.056 ms.
The slowest loop was B row 51 at 16.0004 ms. That row included
3.621 ms HTP execution, 1.256 ms unfold and 10.190 ms FG.

### Turnip at 60 source frames per second

Interval is time between completions. Due measures scheduled input to
readback. The last two columns give interval p95 / due p95. These
measurements describe a depth-two replay with output copies. They do
not measure display cadence, input latency or game performance.

| Case, arm and run | Owner | Interval p50 / p95 | Due p50 / p95 | Due max | First 32 | Last 64 |
|---|---:|---:|---:|---:|---:|---:|
| Plain 70 A b2c62be9 | 9.797 | 16.67 / 17.29 | 19.58 / 20.35 | 21.63 | 17.29 / 20.48 | 17.27 / 20.32 |
| B c4994ea2 | 9.957 | 16.65 / 16.96 | 19.63 / 19.92 | 20.31 | 16.94 / 19.81 | 16.97 / 19.96 |
| B 5eff76b4 | 9.968 | 16.68 / 16.95 | 19.58 / 19.79 | 20.48 | 16.89 / 19.73 | 16.95 / 19.79 |
| A 8fff1c03 | 9.807 | 16.68 / 17.02 | 19.58 / 19.93 | 20.60 | 17.04 / 19.98 | 16.99 / 19.88 |
| Plain 69 A b2c62be9 | 9.080 | 16.66 / 17.35 | 19.60 / 20.28 | 20.99 | 17.00 / 19.92 | 17.38 / 20.50 |
| B c4994ea2 | 9.087 | 16.66 / 17.08 | 19.56 / 19.99 | 21.55 | 17.16 / 20.06 | 17.02 / 19.96 |
| B 5eff76b4 | 9.053 | 16.69 / 17.63 | 19.67 / 20.61 | 21.56 | 17.33 / 20.53 | 17.74 / 20.61 |
| A 8fff1c03 | 9.075 | 16.68 / 17.03 | 19.57 / 19.94 | 21.73 | 18.10 / 21.14 | 16.99 / 19.82 |
| RGSS4 70 A c5be2aaf | 9.891 | 16.64 / 17.61 | 20.68 / 21.58 | 24.79 | 17.49 / 21.37 | 17.71 / 21.70 |
| B 53c3e6bd | 10.015 | 16.67 / 17.03 | 20.64 / 21.76 | 25.29 | 18.84 / 22.81 | 16.97 / 21.06 |
| B 82e668aa | 10.012 | 16.64 / 17.29 | 20.69 / 21.37 | 24.93 | 17.01 / 20.89 | 17.35 / 21.55 |
| A 495bb10b | 9.887 | 16.69 / 17.37 | 20.64 / 21.17 | 24.73 | 17.21 / 21.15 | 17.37 / 21.17 |

Plain 70 due p95 fell by 0.43 / 0.14 ms, even as owner cost rose.
The bypass alone varied by −0.29 / +0.68 ms with identical pixels.
Two comparisons do not establish a pacing win. RGSS4 owner cost rose
0.125 / 0.124 ms and due p95 rose 0.185 / 0.201 ms. The first B's
early due p95 reached 22.81 ms, then settled to 21.06 ms.

## A clue to the RGSS4 stall

In **all four** RGSS4 logs, the longest completion interval (20.85–21.05
ms) and highest due time occur at zero-based timed row 34. In the
pipelined loop, row 35 records its commands before row 34 finishes.
That recording took 4.48–5.08 ms against per-run medians of 0.40–0.44.
The same spike appears with the guard disabled.

The original `25dd9dd8` TAA probe in `jitter_sr_hook.h` compares the
first and last 240×135 center crops in a five-frame window. Replaying
its arithmetic on the phase inputs, assuming the prior fence is ready
each time from lock, only one of 24 windows passes the 1.2 luma gate.
It starts at input 62, passes through the loop reversal at 64 and ends
at 66. The outer crops match exactly. The middle crops differ from
the first by 24.03, 24.35 and 23.61 levels on average. The expensive
motion check then sees 11,299 edges and predicts gain −0.007. The
predicted read is input 67, timed row 35. Each log reports one low
vote and no completed TAA decision.

That timing and vote agree with the model. Fence availability and CPU
time inside the probe were not recorded. A useful follow-up would keep
the HUD worker fixed and repeat the phase fixture with only the TAA
probe toggled. Check rows 34–35 and per-vote CPU time. A separate
sequence readback across all four phases would test whether HUD
protection ever pays for itself here.

## Reproduce offline

Run from the workspace root. The [reducer](hardware.py) checks the
kit manifest, completed wrappers, state, inputs, repeat hashes, phase,
source ordering, correction masks and delivery. See [the kit](DETAIL.md)
for worker pins. The phase input already contains the RGSS offsets.
Keep images, binaries, wrapper logs and JSON private. Omit `--full`
or `--scalar` to skip just the historical or restart comparison.

```powershell
. .\scripts\workspace_runtime.ps1
$python = Resolve-WorkspacePython
$p = 'tools/thor-npu/zerofg/bench/resident/adaptive/joined/protect/worker'
$base = 'staging/zerofg-npu-20261212/paired-phase'
$o = "$base/stroke-detail"
& $python -B "$p/test_score.py"
& $python -B "$p/sparse/test_hardware.py"
& $python -B "$p/sparse/hardware.py" "$o/balanced-ready" staging/zero-next "$base/worker-ab/fixture" staging/zerosr-resolve/monoD --full staging/zero-next/hud-fast --scalar "$o/balanced/sparse.dll"
```
