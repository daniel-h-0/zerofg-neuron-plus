# Pathogenic at 60 FPS with ZeroSR and Neuron+

**ZeroSR and Neuron+ together delivered 119.63–119.87 presentations/s**
in two movement tests on the AYN Thor. Pathogenic sustained 60 FPS on its
own in this room. The main benefit of controlling when the game submits
each frame was how often the NPU correction arrived in time. The first
two game processes exited unexpectedly, so stability is still an open issue.

## Movement with the game's default rendering thread

All five samples used the same short left-right turns in one game process.
The display column counts buffers on the Android game layer. Each
measurement covers approximately 17 seconds.

| Pacing and effects | Game calls/s | Display/s | Gaps over 1 refresh | Midpoints | SR matches | Mean source age |
|---|---:|---:|---:|---:|---:|---:|
| Gamescope 60, effects off | 60.00 | 60.00 | 1,024 / 1,024 | — | — | — |
| Gamescope 60, paired | 59.95 | 118.33 | 29 / 2,029 | 936 / 960 | 548 / 960 | 40.2 ms |
| Layer 60, paired | 59.99 | 119.90 | 2 / 2,059 | 1,020 / 1,020 | 1,006 / 1,020 | 36.5 ms |
| Layer 60 + wait, paired A | 59.90 | 119.87 | 2 / 2,057 | 960 / 960 | 958 / 960 | 34.4 ms |
| Layer 60 + wait, paired B | 59.88 | 119.63 | 6 / 2,052 | 960 / 960 | 956 / 960 | 34.9 ms |

**Where the cap runs matters.** With Gamescope controlling the rate, the
worker spent 6.75 ms waiting in the queue and 3.47 ms waiting for GPU
input per real output. Moving the cap to the Vulkan layer cut those
waits to 3.09 and 1.61 ms. The fixed cap alone accounted for most of
the improvement in SR coverage. It also delivered the highest average
display rate in this comparison.

The **paired-60** profile adds a bounded wait for compositor submission.
It reduced queue time again to 1.09–1.60 ms. The two repeats matched
**1,914 of 1,920** corrections and generated **1,920 of 1,920** midpoints.
The phase history stayed locked for all 1,920 real outputs. Of 4,109
presentation intervals, 4,101 took one refresh and eight took two.
The longest was 16.67 ms. The small difference from the cap alone needs
more repetitions. Use one limiter at a time. For the layer tests I disabled
the Gamescope limiter for the session and confirmed the feedback flag.

A stationary sample in the first process illustrates why the counter on
its own can mislead. Gamescope pacing reached 118.98/s but matched only
103 of 1,020 corrections. Paired-60 reached 119.98/s and matched 960 of
960. These counts use only complete worker batches between the game-side
timestamps in both cases. They exclude the initial display ring's history.

[Skyrim](QUEUE.md) is a different workload. It could lose game frames
before enabling the paired effects. A fixed 60 cap can keep a fast game
from getting too far ahead of the compositor. It cannot supply missing
game frames.

## Godot rendering thread check

Two game processes exited unexpectedly. The first exited after the
stationary paired tests. The second exited during the Neuron Light test.
The failed Light case is excluded. Both Godot logs ended in repeated
`add_instance` errors. One such error also occurred with both effects
disabled, while the Vulkan layer was loaded. No cause is established.

Godot warned about its experimental separate rendering thread on both
launches. For the third launch only, I set
[`rendering/driver/threads/thread_model`](https://docs.godotengine.org/en/stable/classes/class_projectsettings.html#class-projectsettings-property-rendering-driver-threads-thread-model)
to 1 in the temporary test override. The warning disappeared.
This setting is absent from the shipped profiles. The room layout and
render workload can change across launches. Compare rows within a launch.

| Third launch, short turns | Game calls/s | Display/s | One-refresh intervals | Midpoints | Mean time from submission to worker output |
|---|---:|---:|---:|---:|---:|
| Gamescope 60, effects off | 59.95 | 60.00 | 0 / 1,022 | — | — |
| Layer 60, Neuron Light | 59.97 | 120.02 | 2,050 / 2,050 | 960 / 960 | 11.71 ms |
| Paired-60 | 59.85 | 119.75 | 2,043 / 2,048 | 960 / 960 | 20.47 ms |

Light kept jitter reconstruction and NPU frame generation. It omitted the
spatial CNN. The paired test matched 960 of 960 corrections and held
phase lock throughout those batches. Pairing increased the time from
submission to worker output by 8.76 ms. That interval includes queueing.
Successive jobs can overlap, which allows a delivery time above 16.67 ms
at 60 real frames per second.

With stronger input over 59.15 s, the paired game delivered **59.78
present calls/s and 119.57 displayed buffers/s**. I sent 58 alternating
horizontal stick commands at ±0.92 for 530 ms each. The character moved
to the edge of the room, where the fast travel prompt appeared and the
render count changed from 31 to 33 passes. Of 7,072 display intervals,
7,049 took one refresh, 21 took two and **two took four** (33.33 ms).
All 3,480 midpoints in complete worker batches were generated. Of those
3,480 real outputs, **3,478** matched their corrections. Mean source age
was 36.69 ms. The same timed window analyzed independently with logcat
and the active compositor log gave identical worker counts.

The next sample held the character still at the room edge for **193.32 s**.
It measured 59.83 game calls/s and **119.65 displayed buffers/s**.
Of 23,131 intervals, 63 took two refreshes and three took three refreshes.
All 11,520 real outputs in complete batches had matching corrections and
generated midpoints. Neuron+ averaged 6.07 ms here, compared with 9.43 ms
in motion. A stationary test overstates the time available for other work.

At 10 minutes 13 seconds of process uptime the third game log still had
zero `add_instance` errors. A single launch with a different room layout
and session history cannot establish a fix. Repeat the two thread settings
on the same build, including a run without the trial layer, before shipping
a game-specific workaround.

## Test conditions

I ran Pathogenic 1.5.6 (Steam build 27451663) on one AYN Thor on
17 December 2026 UTC. Both the game and the compositor used DD-Turnip
1.7.0. Godot opened a **1280×722** swapchain. DroidDeck reported 1280×720,
the compositor logged a **1280×720 → 1920×1080** resolve and the Neuron+
worker reported **1920×1080 ×2**. The game and the SR input sizes describe
different stages.

The game used a fresh, isolated profile. I selected Bacterium and tested
in the opening room with the controls, health bar and particles visible.
The short movement comparison alternated the left stick between +0.58 and −0.58 on the
horizontal axis for 580 ms per command, 22 commands per case. Input
delivery and the timer ran independently, so the exact positions and
number of turns within the window can vary. The baseline kept the Vulkan
layer loaded for counters, with offsets, scaling effects and generation off.

I checked the room visually outside the timing windows. In this build the
layer counted 31 render passes per frame in the opening room. An earlier
trial with long diagonal inputs moved into danger. The render count
changed, then settled at 35 passes per frame on the restart screen.
That screen produced a perfect refresh histogram. I excluded the transition
and both restart-screen samples. The short tests include the range
of draws per frame from the last eight roughly two-second log samples.
This check applies to this room and build only.

### How to read the measurements

- The [source and display counters](PRESENTATION.md#measurement-and-reproduction)
  use the same time window. The source counts game-side Vulkan present
  calls. The display counts Android SurfaceFlinger presentations of the
  DroidDeck game layer, including generated buffers. A rate slightly above
  120 can result from small timing differences in the refresh intervals.
- Worker totals use complete 60-output batches inside the trimmed display
  window. A match means the correction carried the displayed source ticket.
  An absent match loses that detail contribution. The temporal lock counter
  tracks accepted phase history. Neither counter verifies the image contents
  or proves the exact phase of the Wayland buffer.
- Source age includes one real frame of lookahead and ends at worker output.
  Input handling, final presentation and physical scanout are outside this
  measurement. Image quality and end-to-end latency need separate checks.
- These tests used the instrumented compositor, a private SR socket, ZeroSR15,
  and Neuron+ mode 70 with four workers and corner 1. The normal package
  omits the worker counters and uses the standard socket. See the
  [measurements and build hashes](evidence/pathogenic.json).

The first baseline read straddled a ledger update. The collector now
retries that read, and the analyzer rejects inconsistent sequence counters.
The report uses the repeat baseline.
