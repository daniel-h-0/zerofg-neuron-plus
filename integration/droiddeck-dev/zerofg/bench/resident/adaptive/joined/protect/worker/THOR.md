# Thor results for the five-frame experiment

**Reject the full-frame pass with the original SR graph.** On this workload it improved
the fixed compass and tally when reconstruction completed. It also added
about 3.1 ms to generation and made the real-time path lose most SR
corrections. Keep modes 69 and 70 unchanged.

The device operator ran [the 25dd9dd8 kit](README.md) on Hexagon v73.
The [manifest and exact hashes](README.md#handoff-for-the-isolated-suite)
identify the 32 synthetic 720p inputs, 1080p labels, A control
(`a503f49b2ad0`) and B protected (`5f761eb18eca`). Every run completed
96 measured iterations and recorded the same ready state before and after.
The reduction checked the completed runs, inputs, arms, ordering and driver. Its script needs the private
runs and is not in this repository ([last version](https://github.com/daniel-h-0/zerofg-neuron-plus/tree/5e905675/integration/droiddeck-dev/zerofg/bench/resident/adaptive/joined/protect/worker)).

## Isolated SR plus frame generation

Times in ms are per-run median / nearest-rank p95. The order was A, B, B,
A. Each run covered both cases. The period column counts complete loops
over 16.667 ms, including preparation. These loops have no scanout.

| Case | Arm | FG | Service | Loop | Over period |
|---|---|---:|---:|---:|---:|
| 3-2-70 | A | 9.94 / 10.61 | 15.73 / 16.59 | 15.75 / 16.59 | 3 |
| | B | 13.04 / 13.57 | 18.97 / 19.69 | 18.98 / 19.69 | 96 |
| | B | 13.06 / 13.69 | 18.90 / 19.70 | 18.90 / 19.71 | 96 |
| | A | 9.95 / 10.56 | 15.80 / 16.66 | 15.80 / 16.66 | 3 |
| 1-0-70 | A | 14.44 / 15.03 | 20.31 / 21.42 | 26.65 / 27.98 | 96 |
| | B | 17.64 / 18.15 | 23.53 / 24.28 | 29.83 / 30.94 | 96 |
| | B | 17.59 / 18.20 | 23.53 / 24.32 | 29.83 / 30.83 | 96 |
| | A | 14.51 / 14.98 | 20.35 / 21.06 | 26.60 / 27.82 | 96 |

The eight saved warm-up midpoints repeated exactly within each arm
across both runs and both profiles (SHA-256 prefixes `dc9949744981` and
`f0ad9fe1b28a`). This is one short forward pan, not four independent
quality samples. The probe checks residual layout and non-neutrality but
does not save real endpoints. Mean absolute RGB error on 0–255 fell from
55.125 to 46.929 on compass ink, 44.912 to 40.330 on fixed tally ink and
10.7843 to 10.7711 overall. B changed 4,797 pixels. It removed 2,213
severe errors and introduced 12. Worst 32×32 increase was 0.069. No
changes touched the moving caption, changing digits, cable or fence.

## Turnip 1.7.0 at 60 source frames per second

The same order was used for the plain sequence. The true phase replay
had one A/B pair. Each cell below represents one run. Interval is time
between completions. Due measures scheduled input to readback. The last
column counts readbacks more than two source periods from due. Skips
include warm-up. SR counts cover measured rows only.

| Case | Arm | Interval p50 / p95 ms | Due p95 ms | SR / 96 | Skips | Over 33.33 ms |
|---|---|---:|---:|---:|---:|---:|
| npu60 | A | 16.66 / 17.64 | 20.65 | 96 | 0 | 0 |
| | B | 19.37 / 20.68 | 34.33 | 15 | 52 | 19 |
| | B | 19.34 / 20.37 | 34.07 | 17 | 51 | 12 |
| | A | 16.63 / 17.79 | 21.14 | 96 | 0 | 0 |
| npu60m69 | A | 16.67 / 17.06 | 20.04 | 96 | 0 | 0 |
| | B | 16.65 / 17.45 | 20.32 | 96 | 0 | 0 |
| | B | 16.68 / 17.40 | 20.30 | 96 | 0 | 0 |
| | A | 16.66 / 16.95 | 19.98 | 96 | 0 | 0 |
| npu60j | A | 16.60 / 17.71 | 24.01 | 96 | 0 | 0 |
| | B | 19.50 / 20.91 | 34.23 | 13 | 52 | 15 |

Mode 69 bypassed protection and reproduced identical real and generated
bytes across all four runs. Mode 70 correction masks across the twelve
captured samples were 4095, 528, 132 and 4095. The single phase sample
was corrected only on A. The resulting A and B real images differed.
Neither Turnip comparison isolates HUD quality. Rising queue latency
also means the replay worker waiting interval cannot be treated as HVX
compute time. There is no measurement of power, scanout, v81 throughput,
ordinary gameplay or a faster SR graph in this experiment.

A replacement must first preserve correction coverage and cadence,
then justify its cost on matched endpoints and non-HUD controls. Even
the faster isolated A loop had at most 0.081 ms of p95 headroom here.

## Follow-up with symmetric HTP reconstruction

The operator repeated the Turnip cases using the same A/B workers and
inputs with context SHA-256
`e909c55fb9b052534a24f79c02c9d5b7f7386fc5eb717f0cdaf9eb00d5f5493f`.
Add `--fast staging/zero-next/hud-fast` to the reduction above.
Every run retained 96/96 corrections with zero skips and zero readbacks
beyond two periods. Mode 69 again had identical images. No isolated
pair timing was inferred from these paced measurements.

| Case, in run order | Interval p95 A / B / B / A (ms) | Due p95 A / B / B / A (ms) |
|---|---|---|
| npu60 | 17.02 / 17.21 / 17.36 / 17.04 | 20.03 / 20.27 / 20.38 / 19.91 |
| npu60m69 | 16.92 / 17.47 / 17.01 / 16.91 | 19.74 / 20.54 / 19.84 / 19.72 |
| npu60j, A / B only | 17.03 / 18.04 | 20.95 / 23.52 |

All four plain real streams matched (`3d001674a756`). Both orders
produced the same twelve midpoints within arm A (`9fcf1b157d8c`) and
within arm B (`98a72556c7d7`). Compass ink improved from 53.817 to
43.181 and tally ink from 43.550 to 35.595. Full-image error changed
from 10.0978 to 10.0820. Of 8,482 edits, 3,876 removed severe errors
and two introduced them. The worst patch increase was 0.156.

The single RGSS4 capture also had identical real output. Compass ink
improved from 53.951 to 52.488 and tally ink from 42.572 to 41.395.
There were 158 edits, 65 severe errors fixed and no new ones. Neither
comparison edited the moving caption, changing digits, fence or cable.
This shows the full pass can fit this specific replay with faster SR.
The jittered tail cost, one synthetic scene and single sampled phase
are reasons to keep the pass experimental.
