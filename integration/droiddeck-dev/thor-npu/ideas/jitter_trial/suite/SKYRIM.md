# Skyrim SE on AYN Thor

Measured with the older four-phase resolve. Since 2026-12-21 the default is the
[accumulator](../truth/README.md), so the Lock columns do not describe it.

**For a 120 Hz target, start at 30 fps with Neuron+ ×4.** Use **30 → 120**
for NPU super-resolution or **Lite + N+ 30 → 120** for GPU reconstruction.
At 75% input, each applied Grid corrections on over 99% of measured
SR frames and held four-step history on over 99%.
For GPU generation, try 30 ×3 first. A 60 fps cap with both effects off
only reached about 40 game frames/s here.

These private [Zero Lab 02](droiddeck/lab/README.md) runs used an outdoor
orbit with game TAA off and a 1920×1080 target. The
camera moved automatically. The results describe workload and timing
on this device. They do not measure scanout, latency or image quality.

**Reading the tables.** Cap is game fps × the requested total frames
per original. Game/s counts game publications. Groups/s counts the
compositor's recorded frame groups. Slots/s adds their extra frame slots.
Grid and Lock report the percentages of SR frames with Grid correction
and four-step history, respectively. The Checks counter still says
four-step, see [its current meaning](droiddeck/README.md). The counters run independently.
See [method and evidence](#method-and-evidence) for limitations.

## 30 fps

For NPU SR with Neuron+, choose Normal or Early. Current and Parallel
often ran at the target rate with almost no Grid correction.

| Input | SR and FG | Cap | Game/s | Groups/s | Slots/s | Grid % | Lock % | Runs |
|---|---|---:|---:|---:|---:|---:|---:|---|
| 810p | Lite / Neuron+ | 30 ×4 | 30.00 | 30.00 | 120.00 | 100.00 | 100.00 | L30 LL |
| 810p | NPU / Neuron+ Normal | 30 ×4 | 29.98 | 29.98 | 119.74 | 99.90 | 99.46 | A4N B4N C4N N4 |
| 810p | NPU / Neuron+ Early | 30 ×4 | 30.00 | 30.00 | 119.86 | 99.95 | 99.64 | A4E B4E C4E |
| 810p | NPU / Neuron+ Current | 30 ×4 | 30.00 | 30.00 | 120.00 | 0.05 | 100.00 | A4C B4C C4C |
| 810p | NPU / Neuron+ Parallel | 30 ×4 | 30.00 | 29.99 | 119.97 | 0.04 | 100.00 | A4P B4P C4P |
| 810p | Lite / GPU | 30 ×3 | 30.00 | 30.00 | 90.00 | 100.00 | 100.00 | G30 |
| 810p | NPU / GPU | 30 ×3 | 30.00 | 30.00 | 90.00 | 100.00 | 100.00 | PG30 |
| 810p | Lite / GPU | 30 ×4 | 29.99 | 29.54 | 109.22 | 100.00 | 94.77 | L4 |
| 810p | NPU / GPU | 30 ×4 | 29.99 | 29.79 | 114.69 | 97.54 | 95.08 | PG4 |
| 720p | Lite / Neuron+ | 30 ×4 | 30.00 | 30.00 | 120.00 | 100.00 | 100.00 | L30 LL |
| 720p | NPU / Neuron+ Normal | 30 ×4 | 30.00 | 30.00 | 119.90 | 99.97 | 99.73 | A4N B4N C4N N4 |
| 720p | NPU / Neuron+ Early | 30 ×4 | 30.00 | 30.00 | 120.00 | 100.00 | 100.00 | A4E B4E C4E |
| 720p | NPU / Neuron+ Current | 30 ×4 | 30.00 | 30.00 | 120.00 | 0.00 | 100.00 | A4C B4C C4C |
| 720p | NPU / Neuron+ Parallel | 30 ×4 | 30.00 | 30.00 | 120.01 | 0.05 | 100.00 | A4P B4P C4P |
| 720p | Lite / GPU | 30 ×3 | 30.00 | 30.00 | 89.99 | 100.00 | 100.00 | G30 |
| 720p | NPU / GPU | 30 ×3 | 30.00 | 30.00 | 90.00 | 100.00 | 100.00 | PG30 |
| 720p | Lite / GPU | 30 ×4 | 30.00 | 29.75 | 104.42 | 100.00 | 95.42 | L4 |
| 720p | NPU / GPU | 30 ×4 | 30.00 | 30.00 | 113.63 | 99.60 | 100.00 | PG4 |

An earlier 810p run (t89, `5fcb27e`, TAA off) also held four-step
history in 2,274 of 2,275 measured SR frames with Normal and all
2,258 with Lite at 30 ×4. Those six 25 s windows used a different
build. The tables exclude them.

## 40 fps

With NPU SR, compare correction coverage before choosing a shorter
queue. At 810p, Current retained under 1% of corrections despite a
similar output rate to Early. The 25 ms rows allow the producer to wait
for compositor submission. Each is a single window.

| Input | SR and FG | Cap | Game/s | Groups/s | Slots/s | Grid % | Lock % | Runs |
|---|---|---:|---:|---:|---:|---:|---:|---|
| 810p | NPU / Neuron+ Normal | 40 ×3 | 39.97 | 39.94 | 113.61 | 48.42 | 85.83 | A3N B3N C3N N |
| 810p | NPU / Neuron+ Early | 40 ×3 | 39.91 | 39.89 | 116.40 | 55.88 | 92.16 | A3E B3E C3E NE |
| 810p | NPU / Neuron+ Current | 40 ×3 | 39.96 | 39.96 | 116.72 | 0.57 | 88.98 | A3C B3C C3C NC |
| 810p | NPU / Neuron+ Parallel | 40 ×3 | 39.85 | 39.52 | 106.49 | 0.75 | 59.58 | A3P B3P C3P NP |
| 810p | NPU / Neuron+ Normal 25 ms | 40 ×3 | 39.97 | 39.90 | 118.84 | 70.40 | 98.27 | QN |
| 810p | NPU / Neuron+ Early 25 ms | 40 ×3 | 39.96 | 39.95 | 119.65 | 69.83 | 100.00 | QE |
| 810p | Lite / GPU | 40 ×3 | 39.62 | 19.37 | 56.05 | 100.00 | 0.00 | LG |
| 810p | NPU / GPU | 40 ×3 | 39.93 | 27.24 | 71.70 | 14.24 | 9.60 | PG |
| 720p | NPU / Neuron+ Normal | 40 ×3 | 40.00 | 39.99 | 117.53 | 99.00 | 95.48 | A3N B3N C3N N |
| 720p | NPU / Neuron+ Early | 40 ×3 | 40.00 | 40.01 | 116.46 | 98.39 | 93.15 | A3E B3E C3E NE |
| 720p | NPU / Neuron+ Current | 40 ×3 | 39.99 | 40.00 | 118.70 | 11.20 | 96.90 | A3C B3C C3C NC |
| 720p | NPU / Neuron+ Parallel | 40 ×3 | 39.89 | 39.87 | 118.19 | 25.58 | 95.57 | A3P B3P C3P NP |
| 720p | NPU / Neuron+ Normal 25 ms | 40 ×3 | 40.00 | 40.00 | 119.99 | 100.00 | 100.00 | QN |
| 720p | NPU / Neuron+ Early 25 ms | 40 ×3 | 40.00 | 39.99 | 119.98 | 100.00 | 100.00 | QE |
| 720p | Lite / GPU | 40 ×3 | 40.00 | 28.05 | 76.72 | 100.00 | 6.21 | LG |
| 720p | NPU / GPU | 40 ×3 | 39.98 | 34.99 | 96.64 | 69.64 | 42.50 | PG |

## Frame pacing on Lite

At 720p with Neuron+ ×3, **Fixed** was the most consistent choice for
temporal lock. Off is the default. Adaptive remains experimental. At 810p the
Adaptive setting uses Fixed timing.

| Input | SR and FG | Cap | Game/s | Groups/s | Slots/s | Grid % | Lock % | Runs |
|---|---|---:|---:|---:|---:|---:|---:|---|
| 810p | Lite / Neuron+ Off | 40 ×3 | 38.82 | 37.08 | 111.01 | 100.00 | 65.57 | L40 L |
| 810p | Lite / Neuron+ Fixed | 40 ×3 | 38.74 | 37.48 | 111.94 | 100.00 | 70.40 | Q |
| 810p | Lite / Neuron+ Adaptive | 40 ×3 | 38.74 | 37.17 | 111.07 | 100.00 | 66.25 | launch |
| 720p | Lite / Neuron+ Off | 40 ×3 | 39.93 | 39.91 | 119.65 | 100.00 | 93.24 | Lit1O Lit2O Lit3O Lit4O Lit5O Lit6O Lit7O |
| 720p | Lite / Neuron+ Fixed | 40 ×3 | 40.00 | 39.99 | 119.90 | 100.00 | 99.68 | Lit1F Lit2F Lit3F Lit4F Lit5F Lit6F Lit7F |
| 720p | Lite / Neuron+ Adaptive | 40 ×3 | 39.38 | 39.38 | 118.14 | 100.00 | 56.43 | Lit1A Lit2A Lit3A Lit4A Lit5A Lit6A Lit7A |

In the 720p comparison, Adaptive held lock on every measured frame
in four windows. Two
Off → Adaptive transitions lost lock for the entire window, and the
next consecutive Adaptive window also had zero lock. Those three ran
at roughly 120 slots/s using spatial reconstruction. All seven windows
count in the table.

A separate cold start with Adaptive selected also remained spatial.
Switching to Fixed and then back to Adaptive restored matching before
loading the save. We had to change the setting to continue the test.
This startup is separate from the timed windows. See [delayed frames](PACING.md#delayed-frames) for the
earlier latency study and the later safeguards.

<details>
<summary>More comparisons at 40 fps</summary>

These rows cover the NPU pair at ×2 and two other GPU reconstruction
paths at ×3. Full uses the larger Grid model. Reconstruct uses no Grid
model, so its correction column shows a dash.

| Input | SR and FG | Cap | Game/s | Groups/s | Slots/s | Grid % | Lock % | Runs |
|---|---|---:|---:|---:|---:|---:|---:|---|
| 810p | NPU / Neuron+ Normal | 40 ×2 | 39.97 | 39.94 | 78.68 | 69.51 | 92.99 | A2N B2N C2N |
| 810p | NPU / Neuron+ Early | 40 ×2 | 39.99 | 39.96 | 75.73 | 68.27 | 79.15 | A2E B2E C2E |
| 810p | Full / Neuron+ | 40 ×3 | 36.41 | 32.41 | 97.10 | 100.00 | 16.65 | F |
| 810p | Full / GPU | 40 ×3 | 38.92 | 16.70 | 49.90 | 100.00 | 0.00 | FG |
| 810p | Reconstruct / Neuron+ | 40 ×3 | 39.98 | 39.94 | 119.65 | — | 83.68 | H |
| 810p | Reconstruct / GPU | 40 ×3 | 39.62 | 27.68 | 73.45 | — | 18.52 | HG |
| 720p | NPU / Neuron+ Normal | 40 ×2 | 40.00 | 39.98 | 79.90 | 99.93 | 99.46 | A2N B2N C2N |
| 720p | NPU / Neuron+ Early | 40 ×2 | 39.99 | 40.00 | 78.14 | 98.42 | 92.05 | A2E B2E C2E |
| 720p | Full / Neuron+ | 40 ×3 | 39.23 | 37.15 | 111.41 | 100.00 | 60.62 | F |
| 720p | Full / GPU | 40 ×3 | 39.94 | 22.20 | 63.00 | 100.00 | 0.00 | FG |
| 720p | Reconstruct / Neuron+ | 40 ×3 | 40.00 | 40.00 | 120.00 | — | 100.00 | H |
| 720p | Reconstruct / GPU | 40 ×3 | 39.98 | 35.04 | 97.16 | — | 50.17 | HG |

</details>

## 810p diagnostic follow-up

With Lite and GPU ×3, **30 fps** held history most often. At 32 fps
the compositor counted more slots, then lost throughput at higher
caps. Grid coverage stayed at 100%. Each row is one 25 s window in
a single sweep, so order and load may matter.

| Cap | Producer wait limit | Game/s | Slots/s | Lock % | Run |
|---:|---:|---:|---:|---:|---|
| 30 | Off | 29.98 | 89.76 | 98.12 | AG30 |
| 32 | Off | 31.95 | 93.91 | 90.43 | AG32 |
| 34 | Off | 34.00 | 90.31 | 72.97 | AG34 |
| 36 | Off | 36.00 | 80.00 | 22.45 | AG36 |
| 38 | Off | 37.98 | 68.16 | 7.93 | AG38 |
| 40 | 25 ms | 39.15 | 63.88 | 0.71 | AG40W |
| 40 | Off | 39.80 | 59.26 | 0.00 | AG40 |

The GPU reported a hang in Skyrim's context after AG40, before the
compositor logged the switch to NPU SR. No more scenes arrived.
Testing stopped before AP40 could be measured. The cause is unknown.

**Without frame generation**, four windows per setting at a 60 fps cap
showed a different response. Allowing Lite to wait for submission
improved lock. Synchronous NPU correction increased Grid coverage
at the expense of lock. These were diagnostic settings. Neither test
measured input latency.

| SR | Game/s | Grid % | Lock % | Runs |
|---|---:|---:|---:|---|
| Lite | 39.92 | 100.00 | 59.03 | APL60 BPL60 CPL60 DPL60 |
| Lite, 25 ms | 39.94 | 100.00 | 93.02 | APL60W BPL60W CPL60W DPL60W |
| NPU | 39.99 | 87.54 | 88.77 | APS60 BPS60 CPS60 DPS60 |
| NPU, synchronous | 39.75 | 96.26 | 77.99 | APS60S BPS60S CPS60S DPS60S |

The [t97 evidence](evidence/skyrim-timing-810.json) covers all 77
completed windows, including the [paired NPU timings](SCHEDULING.md#why-check-grid-coverage).
It records 72,287 game publications. The reader missed two entries
each in X2B2 and XQB1 and one in AG32. Elapsed time includes the gaps.
The totals below cover the two earlier sessions only.

## Method and evidence

| Input | Trial | Windows | Game records | Jobs completed / requested | Neuron+ extras produced / requested |
|---|---|---:|---:|---:|---:|
| 810p | t94 | 85 | 78,988 | 56,768 / 56,768 | 108,400 / 108,400 |
| 720p | t98 | 105 | 99,270 | 78,300 / 78,300 | 150,809 / 150,809 |

- [1440×810](evidence/skyrim-810.json) and
  [1280×720](evidence/skyrim-720.json) include all windows in run order,
  source revisions, APK and component digests, settings and trace digests.
  Each row above names the runs it pools. Compare settings within one
  session. The two Lab builds used different APKs.
- Each window covers about 25 s after settling. The game rate divides
  summed intervals (record count minus one per window) by their summed
  time. Keep long gaps. Use only [complete intervals](droiddeck/TESTING.md)
  for each SR, worker and compositor series. Divide summed counts by
  summed time or frame count for that series.
- These builds counted P2 groups at the frame generation bridge, sometimes
  before the original was handed off. A slot could contain a repeated
  image. Output counts cannot establish successful presentation. Worker
  jobs and generated extras have separate counters. Later versions of
  [Checks](droiddeck/README.md) count only complete submitted groups.
- The paired rows used [Normal, Early, Current or Parallel](SCHEDULING.md),
  RGSS 4 and Standard. Neuron+ used mode 70 with four workers. With SR
  off it processed 720p directly or padded the 810p frame to 1080p.
  The table rows have no queue wait unless they name a wait, Fixed or
  Adaptive. The JSON also includes single-stage and 60 fps controls.
