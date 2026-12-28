# First picture, motion startup and mode changes

On 28 December 2026 the Thor produced its first corrected picture from 540p input
in **181 ms** and its first registered motion result at **813 ms**.
Compiling the whole request in the foreground took 231 ms and 1,490 ms.
Deferring motion left more time with just spatial correction. Of 192
inputs, 154 ran registered motion with staggered preparation and 181
with the foreground compile.

These private experiments leave all renderer defaults unchanged.
Each process replayed the same 24 inputs in order with four labelled
jitter phases. The Adreno 740 at 615 MHz ran Turnip 27.0.0-devel with
1920×1080 output and Mesa's disk cache disabled. The tests used an
isolated application cache. Paired traces measure input to offscreen
fence, including compilation and submission. They exclude game rendering
and display scanout. A full gameplay test is still needed for contention
and sustained pacing.

## Starting with only the required programs

The QJ controls use the shared layout and the
[one-row coarse search](POST_CACHE.md#a-smaller-coarse-search-loop).
The earlier [720p tradeoff](POST_CACHE.md) still applies. Each cold
process begins empty. The variants below all render the spatial
correction first and retain the real phase detector.

* **Control** builds every ordinary fallback at first use. **Lazy**
  postpones the four-phase resolve and camera programs when a labelled
  GPU accumulator can handle the draw. If that accumulator fails,
  the fallback programs are still built before use. CPU Vulkan fault
  injection matched the eager control with both a failed accumulator
  and a failed fallback.
* **After** starts the indicated number of private compilation jobs on
  input 1 after a matching first submission. **Lead** starts one job
  for the costly post resolve on input 0, then launches the remainder
  after a matching first submission. Both use lazy fallback creation.
* **Partial** loads the cache from six spatial submissions. **Warm**
  reopens the resulting complete file. The jobs start after submission
  in both cases. A loaded cache skips the early launch, even if it
  lacks the requested family.

A 1,200 ms allowance limits how long to keep showing spatial output
while waiting. The corresponding cap is 72 inputs at 60 Hz and 48 at
40 Hz. Entry requires every requested job to finish and a still valid
device, layout, source size and request. The first eligible draw merges
the matching caches. Cancellation and expiry leave foreground creation
available. Changing a setting back cannot revive a rejected job. The
allowance cannot bound a driver call already in flight. Lead also
requires an explicit allowance of at least 200 ms for initial work,
220 ms here. That threshold is a scheduling input only.

The table gives fence times in milliseconds from input zero. **Entry**
is the zero-based input that first uses temporal reconstruction.
**Motion** requires an actual registered source. **1 s** and **Total**
count registered motion results in the first second and the complete
run. **Over** counts busy intervals after input zero exceeding the
requested frame period. Each input waits for the previous fence.

| Height | Hz | Request | Build | First | Entry | Temporal | Motion | 1 s | Total | Over |
|---:|---:|---|---|---:|---:|---:|---:|---:|---:|---:|
| 540 | 60 | Ordinary | Control | 230.360 | 7 | 772.620 | — | 0 | 0 | 1 |
| 540 | 60 | Ordinary | Lazy | 172.586 | 7 | 717.673 | — | 0 | 0 | 1 |
| 540 | 60 | Ordinary | After 3 | 173.408 | 16 | 438.575 | — | 0 | 0 | 0 |
| 540 | 60 | Motion | Control | 230.712 | 7 | 1429.099 | 1490.457 | 0 | 181 | 1 |
| 540 | 60 | Motion | Lazy | 173.645 | 7 | 1389.306 | 1450.675 | 0 | 181 | 1 |
| 540 | 60 | Motion | After 3 | 172.411 | 45 | 924.544 | 970.929 | 2 | 144 | 0 |
| 540 | 60 | Motion | After 4 | 172.764 | 45 | 925.000 | 970.890 | 2 | 144 | 0 |
| 540 | 60 | Motion | Lead 4 | 181.455 | 35 | 765.549 | 812.525 | 12 | 154 | 0 |
| 720 | 60 | Motion | Control | 233.747 | 7 | 1446.427 | 1508.776 | 0 | 181 | 1 |
| 720 | 60 | Motion | Lazy | 176.223 | 7 | 1379.964 | 1442.405 | 0 | 181 | 1 |
| 720 | 60 | Motion | After 3 | 175.420 | 45 | 929.092 | 975.745 | 2 | 144 | 0 |
| 720 | 60 | Motion | Lead 4 | 181.843 | 35 | 766.572 | 814.951 | 12 | 154 | 0 |
| 720 | 60 | Motion | After 4 | 174.414 | 45 | 928.900 | 974.851 | 2 | 144 | 0 |
| 540 | 40 | Motion | Control | 233.455 | 7 | 1495.347 | 1581.177 | 0 | 181 | 1 |
| 540 | 40 | Motion | After 3 | 172.744 | 30 | 913.112 | 986.789 | 1 | 159 | 0 |
| 540 | 40 | Motion | Lead 3 | 182.224 | 26 | 824.281 | 896.412 | 5 | 163 | 0 |
| 540 | 60 | Ordinary | Partial | 5.347 | 16 | 280.194 | — | 0 | 0 | 0 |
| 540 | 60 | Ordinary | Warm | 5.933 | 7 | 129.190 | — | 0 | 0 | 0 |
| 540 | 60 | Motion | Partial | 5.232 | 33 | 566.780 | 613.923 | 24 | 156 | 0 |
| 540 | 60 | Motion | Warm | 5.937 | 7 | 129.891 | 178.603 | 50 | 182 | 0 |

The 40 Hz trial used three jobs for motion because the requested rate
was below 48 Hz and the allowance was at least 900 ms. On 60 Hz motion
the earlier start helped more than an extra job after the first draw.
This rule was tested at just two rates.

All 144 QJ display readbacks matched their corresponding
[earlier controls](POST_START.md). The two forced entries at input 11
matched each other after cancellation. The six first pictures also
matched. The paced runs deliberately vary the entry point. Compare full outputs only at
the same entry.

## Keeping usable history during a mode change

The QR and QT switches used the original coarse shader on 540p inputs
at 60 Hz. Keep their times separate from the cold startup tests above.
Both start alternate preparation on a real eligible temporal draw and
require its successful submission. Waiting is bounded to 90 inputs or
1.5 s, whichever expires first. A size, layout, format, device, cache
or mode mismatch invalidates that job.

In QR the first request at input 12 interrupted an unfinished worker.
Switching immediately cost 725.225 ms. Showing 51 additional spatial
draws during compilation reduced the switch itself to 14.601 ms.
The first registered result arrived 1,032.493 ms after the request,
against 904.019 ms with the foreground stall. The reverse switch took
12.799 ms with the ordinary programs already prepared. A cancelled
request followed by reactivation incurred 719.537 ms.

QT repeated the forward switch and added temporary ordinary temporal
reconstruction on the existing shared layout. Only a verified draw
with usable ordinary programs can take that route. A fresh accumulator
starts when the motion family takes over. The **Cycle** time is the
first complete four-phase source cycle after the request, while
**Motion** additionally requires registration. **Fallback** counts
extra draws while waiting. **Valid** counts ordinary draws with all
four phases, the correct head and a submitted history. **Peak** is the
longest fallback draw. **Busy** is the first draw in the new family.
Times are milliseconds. **Over** counts busy intervals from the request
onward. Columns for counts and timings use the same clocks as above.

| Request input | During wait | Entry | Fallback | Valid | Peak | Busy | Cycle | Motion | Total | Over |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 12 | Foreground | 19 | 0 | 0 | — | 722.313 | 900.612 | 900.612 | 169 | 1 |
| 12 | Spatial | 71 | 52 | 0 | 3.646 | 15.642 | 1049.880 | 1049.880 | 118 | 0 |
| 12 | Ordinary | 70 | 51 | 48 | 5.685 | 13.877 | 172.974 | 1032.465 | 119 | 0 |
| 12 | Re-request | 40 | 11 | 8 | 5.248 | 719.680 | 172.438 | 1249.452 | 148 | 1 |
| 144 | Ordinary | 151 | 0 | 0 | — | 13.934 | 177.923 | 177.923 | 38 | 0 |

Ordinary reconstruction supplied useful history after 173 ms but
delayed true motion by 132 ms relative to the immediate switch. The
re-request changed back to ordinary at input 30 and requested motion
again at 33. The worker stayed cancelled and the next approved draw at
40 paid the full cost. The final row gave the worker time to finish.
Both a cold switch and a rapid reversal remain important controls.

Two independent display checks covered this temporary path. A short
pair ended after five ordinary fallback draws with the real worker
still pending. A separate pair held the ordinary family for inputs
19–25 and entered motion at 26. In each pair a fixed ordinary render
path supplied the control during the same inputs. The first pictures, the common 24-frame
prefix and both complete sequences matched. The 120 readbacks in QT
are separate from QR's 96 forward and reverse checks.

The software Vulkan replay deliberately abandoned recordings at inputs
19, 20, 23, 26, 27, 31 and 35 before submitting each retry. It checked
the accumulator, identity, history, probe and counters on rollback.
Destroying the ordinary family at 26 requires a cleared accumulator
cursor. Restoring the old cursor would point at destroyed resources.
All submitted states and complete display bytes agreed with the two
uninterrupted controls. The abandonment test runs only in the CPU harness.

## Spatial shader compilation

QI isolates one change in the GPU spatial network. An explicit
GLSL `[[dont_unroll]]` on the 11-group loop lowered the cost of building
the filter. At 540p the foreground build took 153.635 ms with the
original and 38.120 ms with the loop hint. The next complete cache
reduced both to roughly 0.008 ms.

The Android executables differ by one bit. In the embedded SPIR-V
module for `zsr_cells.frag` the loop control at byte 7,624 changes
from 0 to 2. Every arithmetic instruction, weight and texture operation
in the SPIR-V is identical. The actual device compiler can still change
the generated instructions. All 192 readbacks matched across four
paired checks. These covered ordinary, motion and a forced late start
at 540p, and motion at 720p. First pictures were also compared at each
resolution.

Each table entry lists the original then the hint. Run indices identify
the actual order. **First** and **Motion** use the same clocks as the
startup table. Deltas in microseconds take the median of per-input
differences, hint minus original. Each pair used every input from 72
through 191 with active motion in both traces. **GPU** measures render
work, **Busy** covers input to fence. Positive values cost time.

| Height | Build | Indices | First ms | Motion ms | Matched | Δ GPU µs | Δ Busy µs |
|---:|---|---|---:|---:|---:|---:|---:|
| 540 | Control | 0,1 | 230.868 / 115.144 | 1499.604 / 1382.151 | 120 | 66.0 | 165.5 |
| 540 | Lead | 3,2 | 181.847 / 58.998 | 829.460 / 790.808 | 120 | 67.0 | 81.0 |
| 540 | Lead | 16,17 | 185.386 / 59.097 | 833.316 / 791.214 | 120 | 65.0 | 120.5 |
| 720 | Control | 10,11 | 232.585 / 117.109 | 1497.000 / 1384.028 | 120 | 117.5 | 118.5 |
| 720 | Lead | 13,12 | 183.866 / 60.827 | 804.241 / 643.582 | 120 | 119.0 | 137.0 |
| 720 | Lead | 14,15 | 184.235 / 60.203 | 783.527 / 793.408 | 120 | 117.0 | 157.5 |
| 540 | Partial | 19,22 | 4.632 / 4.526 | 798.615 / 832.167 | 120 | 67.0 | 61.5 |
| 540 | Warm | 20,23 | 6.571 / 5.846 | 179.448 / 179.482 | 120 | 67.0 | 122.0 |

The cold first picture arrived about 115–126 ms sooner. Time to
motion varied across the two 720p lead pairs. The hint cost 65–67 µs
per frame on the GPU at 540p and 117–119 µs at 720p. All 40 individual
24-input loop medians had the same direction. Keep the original shader
for sustained use. The [cold-only follow-up](POST_CELL.md) measures
a switch back to the original shader and the cost of early exit.

## Rechecking the records

The [compact evidence](evidence/turnip/post-budget.json) records input
and build hashes, per-process timing and actual registration counts,
software rollback checks and the matched GPU intervals. Timings ending
in `_us` use microseconds. `cell_ns` uses nanoseconds. Null times identify
untimed pixel controls or a draw that never ran. The short controls
cannot establish image quality on other content.

Run the checks from the workspace root. They also recompute the loop
hint's SPIR-V digest from the embedded original and verify the byte
offset, independent of a local shader compiler.

```sh
python3 -B -m unittest discover -s integration/droiddeck-dev/zerosr/tests/quality -p test_zerosr_post_budget_evidence.py
```
