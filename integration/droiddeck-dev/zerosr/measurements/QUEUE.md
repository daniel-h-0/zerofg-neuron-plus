# GPU queue depth and source pacing

> Measured with the older four-phase resolve. Since 21 December 2026 the default is the [accumulator](../TEMPORAL.md). What this page says about history and locks does not describe it.

**AYN Thor · 17 December 2026 UTC · Skyrim Special Edition · DD-Turnip 1.7.0 on both sides · 120 Hz**

At 1280×720 → 1920×1080 ×2, the most reliable result with the original
graphics settings came from pacing the game at 40 FPS. The game submits one
real frame every 25 ms. The display alternates approximately one and two
refreshes between pictures. That is still uneven compared with the 8.33 ms
target at 120 Hz.

## Original graphics settings

| Game-layer policy | View | Presents/s | Max gap | Midpoints | SR matches | Mean source age |
|---|---|---:|---:|---:|---:|---:|
| Uncapped | Fixed | 52.20 | 66.66 ms | 25/660 | 1/660 | 42.3 ms |
| Wait for submission only | Fixed | 96.91 | 33.33 ms | 598/600 | 0/600 | 61.4 ms |
| Fixed 45 | Fixed | 89.64 | 25.00 ms | 540/540 | 536/540 | 47.4 ms |
| Fixed 45 | Turns | 88.28 | 50.00 ms | 759/780 | 470/780 | 51.8 ms |
| Submission wait + fixed 48 | Turns | 93.26 | 41.64 ms | 777/780 | 89/780 | 58.2 ms |
| Adaptive | Fixed | 84.24 | 25.01 ms | 480/480 | 478/480 | 50.3 ms |
| Adaptive | Turns A | 81.35 | 25.00 ms | 720/720 | 706/720 | 52.7 ms |
| Fixed 40 | Turns | 79.94 | 16.68 ms | 720/720 | 720/720 | 52.4 ms |
| Adaptive | Turns B | 83.01 | 25.00 ms | 780/780 | 766/780 | 50.7 ms |

The uncapped game can publish a new phase while the compositor is still
processing the previous one. Discontinuities reset the phase history and
invalidate delayed inputs. A receipt after queue submission restored the
sequence in the fixed view. It also exposed a second bottleneck. With only
that receipt, the worker spent 20.05 ms in the queue and 10.07 ms waiting
for the GPU input fence. Every correction arrived too late or was skipped.

With adaptive pacing the fixed view averaged 2.77 ms in the work queue
and 9.50 ms on the fence. In the turns the two waits together averaged
14.24 and 12.67 ms. A fixed 40 game cap kept **all 1,536 intervals within
two refreshes** in its second run. The earlier fixed 40 run did the same
for all 1,489 intervals. See the [earlier Gamescope cap tests](PRESENTATION.md)
for the same type of turn with a different limiter.

## Rendering cost

The lighter configuration disabled Skyrim's TAA, ambient occlusion,
volumetric lighting and depth of field. With the trial effects and frame
generation off, the game layer showed **56.46 presentations/s** through
four turns. A ten-second compositor window counted 546 game frames.
Even without the paired workload, this view did not sustain a new game
frame every 16.67 ms.

The compositor's shift detector saw too little effective jitter and
switched to spatial SR. That decision is based on observed motion. It
does not identify a game's TAA setting. The earlier implementation also
stopped requesting pacing when that happened. The revised game layer
keeps requesting pacing after auto-skip. The compositor can acknowledge
that submission without marking any temporal phase as usable.

| Lighter graphics, turns | Presents/s | Longest gap | Matching corrections |
|---|---:|---:|---:|
| Before auto-skip fix, A | 101.51 | 50.01 ms | 75/900 |
| Before auto-skip fix, B | 103.74 | 50.01 ms | 223/900 |
| Adaptive after fix, A | 95.49 | 25.01 ms | 778/780 |
| Adaptive after fix, B | 98.23 | 33.32 ms | 834/840 |
| Adaptive after fix, C | 97.54 | 41.65 ms | 826/840 |
| Fixed 50 | 99.85 | 41.65 ms | 813/840 |
| Fixed 55 | 102.03 | 41.66 ms | 719/840 |

Each of these seven runs generated every midpoint in the complete worker
batches. None had a temporal lock. The three adaptive runs after the fix
matched 2,438 of 2,460 corrections. Fixed 55 traded spatial coverage for
about two extra presentations per second over fixed 50.

For a third test the shadow map went from 1024 to 512, shadow distance
from 3000 to 1500 and grass fade distance from 1000 to 500. Water
reflections, tree shadow reception and the 64-bit HDR render target were
disabled. Resolution stayed at 720p. These changes reduce image detail.
They are **not** part of any profile. The shift detector again selected
spatial-only SR.

| Reduced detail, turns | Presents/s | Longest gap | Matching corrections |
|---|---:|---:|---:|
| Adaptive A | 103.98 | 33.33 ms | 900/900 |
| Adaptive B | 107.86 | 41.65 ms | 900/900 |
| Fixed 55 | 108.69 | 49.98 ms | 846/900 |
| Fixed 60 A | 115.28 | 41.65 ms | 805/1,020 |
| Fixed 60 B | 116.06 | 33.31 ms | 817/1,020 |
| Fixed 60 + submission wait A | 115.80 | 33.32 ms | 957/1,020 |
| Fixed 60 + submission wait B | 113.93 | 66.63 ms | 884/1,020 |
| Fixed 60 + submission wait C | 116.23 | 33.33 ms | 1,000/1,080 |

The combined setting produced all 3,120 requested midpoints in the
complete batches. Matching corrections rose from 79.5% with the fixed
cap alone to **91.1%** with the wait. Of 6,536 presentation intervals,
6,302 were one refresh long. A ten-second compositor window in run A
reported 578 game frames and 577 generated frames. One eight-refresh
gap in run B is a reason to keep testing long frames. These runs do
not establish sustained 60 real frames or 120 evenly spaced outputs.

## Using the profiles

Use both files from one profile. Keep the existing 120 Hz display mode and
check the actual source rate. The Skyrim runs cleared the Gamescope limiter
for that session. The profiles do not change any external limiter. Stacking
limiters can introduce long gaps.

- `paired-40` sets `pace_fps=40` in the Linux/Android game layer. Values
  from 30 through 120 are supported. This is a per-process present cap.
  It can also affect menus and continues if the compositor goes away.
- `paired-adaptive` sets `queue_us=25000`. This is the maximum time
  budget from publication through the game's present call and receipt
  polling. It is independent of the advised frame period. Use this
  experimental profile only for ×2 on a 120 Hz display.
- `paired-60` combines the same queue wait with `pace_fps=60`. This is a
  throughput experiment for lighter games. It gives up the controller's
  ability to slow down when the view gets expensive.
- `paired` omits both controls. Missing or out-of-range values disable each
  control. If both are set, the fixed rate overrides the advised rate and
  the queue wait still applies. Avoid an additional external limiter.
- No profile here sets `queue_next`. With a fixed rate and a queue wait,
  `queue_next=2` asks a game layer that knows the key to move the receipt
  check and the cap to the entry of the next present. The DroidDeck panel
  writes it, with `pace_fps=60` and `queue_us=25000`, for Grid Lite with
  Neuron+ or ZeroFG GPU generation, jitter on and a source cap of exactly
  60. It writes it in no other case. The game layer cannot identify a
  paired route. Never add this key to a paired profile. A game layer that
  predates the key ignores that line and still applies `queue_us` after
  each present. Either wait needs a compositor that writes a receipt on
  the Grid Lite route. The measurements on this page predate the key.
  A deferred present takes the submitted work and advances the phase before
  it waits. The previous receipt can arrive during the wait. If another
  presenter closes a newer frame meanwhile, the older frame is discarded
  to keep the shared ledger in order. A pass already recorded before the
  present call may still have the old phase.

### Feedback protocol

The first 384 bytes of the phase file keep the v1 layout. A request in the
reserved word asks the compositor to write a 32-byte receipt after that
record. This is enabled only for the standard private ledger. After the
Vulkan submission succeeds, the compositor associates the incoming fold
with its ticket and replies with the process, frame index, monotonic stamp,
sequence and suggested period. The delayed display ticket stays separate.
The receipt says that work was queued. GPU completion is measured later.

Temporal routes without the NPU grid (Grid Lite, Grid Full or no grid)
have no fold to associate. With a phase lag of zero, each new active source
gets its own receipt. The compositor writes it after the Vulkan
submission of the recording that carries that source. A repeated draw
of the same source gets none. Immediately before writing, it reads
the ledger again. If the game has published another frame, the stamp or
process has changed, the record is inactive or more than 100 ms have
passed, no receipt is written. The game's own deadline then applies.
These receipts suggest the protocol's shortest period, 16.667 ms, unless
Adaptive Lite pacing is armed, which suggests 25 to 26.25 ms ([PACING.md](PACING.md)). A fixed
`pace_fps` still sets the rate. Without one, a matching receipt lets the
game present at up to 60 FPS. Unlike the paired route, these routes
do not acknowledge an inactive record. This includes the period after
jitter auto-skip.

The game checks after a successful single-swapchain present. A missing,
malformed, mismatched or stale receipt gives no rate advice. A recent
older receipt permits bounded polling in 200 µs sleeps. A matching one
lets the layer pace the next submission. No Vulkan queue is drained.
Scheduler oversleep or a slow present can exceed the budget.

If the polling deadline expires, adaptive pacing returns control to the
game immediately. The next matching receipt sets a period measured from
that return. This avoids a short catch-up frame after a timeout. A fixed
cap keeps its own schedule. The layer's host regression covers this change.
The device measurements on this page predate it.

The compositor starts at 20.83 ms per source. On each eligible worker
fence, it estimates how long the fold has been in flight. If less than
8 ms remains for inference and unpack, it lengthens the next period by
1.25 ms. With over 10 ms left, it shortens the period by 0.125 ms. The
range is 16.667–25 ms. A source that cannot maintain 40 FPS can still
overload the queue. Neither control overrides frame identity, forces
temporal accumulation or substitutes GPU motion estimation.

## Evidence

[Sanitized results](evidence/queue.json) include the full interval histograms,
worker counters and hashes. The `probe` build tested submission waits and
fixed caps. The `adapt` build added feedback and compensation for small sleep
errors. The `gate` build also accepts a pacing request after jitter auto-skip.
All used a private SR socket and the worker instrumentation in
[presentation.patch](../suite/presentation.patch). The private arm64 archive contains
the regular compositor without those two changes.

Tests used the same outdoor save, Neuron+ mode 70, four workers, corner 1,
ZeroSR15 and a session-only Gamescope limit of zero. Each turn sample used
four alternating 3.45 s right-stick inputs at 68%. The capture includes
lead-in and settling time. Camera position, lighting, other actors and
clocks could vary. These are sequential samples on one unit.

[Measurement details](PRESENTATION.md#measurement-and-reproduction) cover
the SurfaceFlinger rings and complete 60-output worker batches. Source age
includes one frame of lookahead and ends at queue output. A match checks
a correction's source ticket. It cannot establish the exact phase of the
Wayland buffer, image quality or physical display latency. The game-layer
presentation count includes both real and generated buffers. It must not be
read as a count of independent simulation steps.
