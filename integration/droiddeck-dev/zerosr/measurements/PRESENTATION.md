# Live frame pacing on AYN Thor

> Measured with the older four-phase resolve. Since 21 December 2026 the default is the [accumulator](../TEMPORAL.md). What this page says about history does not describe it.

**17 December 2026 UTC · DroidDeck · DD-Turnip 1.7.0 on both sides · 120 Hz · 1280×720 → 1920×1080**

The settings advice below is from that day. [SKYRIM.md](SKYRIM.md) has later runs.

For Skyrim in this outdoor area, start with **40 real FPS and Paired ×2**
if spatial detail matters. **30 ×2** gave the most even spacing. **Neuron
Light** produced more updates during turns at the cost of the spatial CNN.
All three choices use Neuron+ on Hexagon. No automatic caps or profile
switches were added.

## Skyrim outdoors

The same save ran throughout the outdoor tests. The player stayed in place.
The moving tests used four alternating 3.45 s right-stick turns at 68% input.
Each timing window includes the lead-in and settling frames. These were
successive runs. The world, light, device clocks and exact camera positions
could vary.

| Profile and input setting | Presentations/s | Longest gap | Midpoints produced | Matching SR tickets |
|---|---:|---:|---:|---:|
| Paired, 30, turns | 60.00 | 16.68 ms | 480/480 | 480/480 |
| Paired, 40, turns A | 79.15 | 41.67 ms | 645/660 | 653/660 |
| Paired, 40, turns B | 78.34 | 41.66 ms | 632/660 | 649/660 |
| Paired, limiter off, turns | 54.94 | 74.98 ms | 87/840 | 17/840 |
| Neuron Light, limiter off, turns | 89.77 | 33.34 ms | 720/720 | — |
| Paired, 30, fixed view | 60.00 | 16.68 ms | 420/420 | 420/420 |
| Paired, 40, fixed view | 79.97 | 16.67 ms | 540/540 | 540/540 |
| Paired, 45, fixed view | 78.49 | 66.66 ms | 480/660 | 258/660 |
| Paired, 60 requested, fixed view | 65.17 | 58.30 ms | 303/600 | 4/600 |
| Paired, limiter off, fixed views A / B | 60.25 / 50.22 | 66.67 / 58.32 ms | 210/1080 and 67/780 | 55/1080 and 1/780 |
| Neuron Light, limiter off, fixed view | 95.20 | 33.33 ms | 780/780 | — |
| Neuron with GPU Grid Lite, limiter off, fixed view | 72.51 | 33.33 ms | 600/600 | — |

At 30 ×2 all 1,089 intervals during turns were two refreshes long. At 40 ×2
the panel has to alternate one and two refreshes to fit 80 pictures into
120 slots. The two moving runs had 14 and 28 gaps of three or more refreshes.
The 45 FPS request delivered a similar average with much worse gaps.

### GPU waits and correction coverage

During uncapped turns, the worker waited **16.56 ms** on the GPU fence
after **18.38 ms** in the work queue. Only 112 of 840 selected source
tickets were one behind the incoming frame. The jitter history frequently
restarted. A discontinuity invalidates the delayed picture and can suppress
both the residual and the midpoint. At 40, fence waits fell to 3.69 and
3.73 ms. Mean source age at queue output was 42.81 and 42.16 ms including
lookahead. Waiting for a late residual would add latency to this path.

The [game-side pacing comparison](QUEUE.md) measures how limiting real-frame
submission changes these waits. It keeps the same source checks. A predictor
that uses the latest available correction on the wrong picture can improve
a counter while making moving edges worse.

## Light scenes and menus

| Scene with Paired ×2 | Time | Presentations/s | One-refresh intervals | Matching SR tickets |
|---|---:|---:|---:|---:|
| Skyrim looking straight up, sky and trees | 42.74 s | 118.41 | 5,003/5,061 | 2,388/2,460 |
| Skyrim main menu, session limiter cleared | 40.43 s | 119.18 | 4,784/4,818 | 2,344/2,400 |
| Skyrim main menu, original pacing | 12.43 s | 79.74 | 494/991 | 478/480 |
| Gloomwood animated menu, original pacing | 18.13 s | 59.46 | 18/1,078 | 479/480 |

The sky view is the lightest in-game case. Four nearby compositor windows
reported 594–599 game frames and 583–592 generated frames per ten seconds.
The longest Android gap was 49.98 ms. The menu and sky results establish
that the paired path can approach 120 on this device. Sustained 120 in a
representative outdoor scene remains open.

Gamescope advertised a 60 FPS limit while the Skyrim menu supplied 40.
Removing the limit for that session raised the measured input to about 61.
The advertised limit stayed at 60 even when limiter feedback changed from
one to zero. Use game submissions and the layer timeline to verify the
effect. Persistent preferences stayed unchanged.

## Live profile changes

The timing runs used the first instrumented build. Two transitions away
from Paired produced QNN graph error 1003. The FG and effects readers poll
separately. One can change the VTCM policy while the other still requests
HTP. The original lock serialized inference and generation calls but left
session creation and the memory held between calls unprotected.

The revision serializes session open and close with the DSP worker. While
a session holds VTCM exclusively, SR retires a late ticket, invalidates
its output and wakes the waiter. With per-pair memory or no FG session,
HTP can run. No GPU estimator is substituted.

A second instrumented build alternated Paired and Neuron Light six times
each way in the Skyrim menu, keeping ×2 throughout. All 12 transitions
opened the requested lease. No HTP run failure or QNN graph error was
logged. Afterward, 1,106 game-layer presents spanned 13.823 s (79.94/s).
All 480 real outputs in complete batches had matching corrections and
generated midpoints. Profile changes still reopen the FG session and
can pause output. The revised build has not repeated the outdoor matrix.

## Measurement and reproduction

[Results and exact build hashes](evidence/presentation.json) separate the
initial run from the switch test. Both used a temporary SR socket so the
installed daemon could remain idle. The private package uses the normal
socket and omits the instrumentation. Tests used cached ZeroSR15, mode 70,
four workers and corner 1. No game files, screenshots or private logs
are included.

1. To record worker counters, apply `presentation.patch` from the review
   archive **after** `droiddeck.patch` at the same pinned DroidDeck root
   and rebuild the compositor. For presentation intervals alone the
   uninstrumented compositor suffices.
2. Start the game and hold the same profile and view long enough to clear
   the previous 127-entry display history. Verify the driver in the session
   graphics report. In an authorized Android shell, run
   `sh presentation.sh 31` and save stdout to a file. The script reads one
   game layer and filtered timing logs. It does not start, configure or
   stop anything. Keep screen captures outside the timing window.
   For a game running the trial layer with one swapchain and
   `step_on=present`, pass its readable ledger path as a second argument,
   e.g. `sh presentation.sh 31 "$JITTER_TRIAL_SHM"`. Check that the
   path is set and belongs to the game. An omitted or empty path selects
   display-only measurement.
3. Run `python presentation.py capture.txt`. The analyzer merges overlapping
   SurfaceFlinger latency rings by their actual present timestamp (column
   two). It skips pending and zero timestamps, checks continuity, and counts
   intervals over elapsed time. Without a ledger the first ring includes
   recent history. With a ledger the analyzer restricts display timestamps
   and worker batches to the interval between two game-side samples.
   It rejects torn, stale or non-progressing records and changes of PID
   or swapchain size. The source rate counts Vulkan present calls, including
   calls that might subsequently fail. It cannot measure simulation rate.
   See [Pathogenic](PATHOGENIC.md) for a live comparison.
   A missing worker log yields a null worker summary. The live runs used
   the same ring format with counters from the active compositor log.

Worker counts cover only complete 60-output batches inside each display
window. A match means the uploaded residual ticket equaled the delayed
source ticket. Lock counts track the jitter history. Neither proves that a
Wayland buffer had the correct game-side phase. Per-stage means include
skipped work as zero or near zero. Source age ends at queue output.
SurfaceFlinger reports game-layer buffer presentations without distinguishing
real and generated pictures. These measurements cannot establish pixel
quality, physical scanout or input-to-photon latency.
