# ZeroSR and Neuron+ on one Hexagon v73

This page describes the prebuffered service benchmark. For the compositor
queue, exact residual matching, and live GPU measurements, see [Turnip](TURNIP.md).

Thor ran the two sessions together. The original owner reserved its fast scratch
memory (VTCM) for the lifetime of the connection. At 1080p the FG request is
8,125,440 of 8,388,608 bytes. Reducing the lifetime of that request was enough
to run both models at full width. The tests do not establish HTP's peak allocation.

## Execution

1. HTP computes the spatial residual for real input C. The daemon unfolds the
   tiled output into one linear R8 image. At 1.5× the NEON path processes 16
   tiles per iteration. The probe checks all 2,073,600 addresses on the first output.
2. After HTP completes, HVX leases VTCM, refills the band and pyramid data,
   generates the midpoint between A and B and releases VTCM within the timed
   RPC. The client requests this with `zfn_open_cached(..., ZFN_CACHE_PAIR)`.
   Older owners reject the request. Ordinary `zfn_open` retains its old policy.
3. During step 2, a CPU thread applies C's actual HTP residual to a prepared
   bicubic base and writes a third Android hardware buffer. The thread joins
   before that buffer becomes B or the single HTP output is reused. Generated
   images never enter SR history.

This schedule spends **one additional source interval of lookahead**. It
measures steady-state throughput. A real presentation path also pays for the
GPU fold, base reconstruction, fences, copies, the game, queueing and scanout.
The test starts with folded luma and a bicubic base already in RAM. It includes
the input copy, both services, output preparation and the worker join. It
excludes cold start, file I/O and display. No Turnip or system Vulkan driver
participates. A pair has 16.67 ms at 60 Hz. Showing both images at 120 Hz
additionally needs two well-spaced 8.33 ms slots.

## Thor results, 17 December 2026 UTC

Milliseconds per pair, mode 70, four workers, corner 1, midpoint 0.5,
1080p output. Quantiles use nearest rank. The denominator includes loop wraps.

| Source | Schedule | Median | p95 | Over 16.67 ms |
|---|---|---:|---:|---:|
| Gloomwood 720p, four real inputs | DDR, serial | 23.19 | 24.65 | 240/240 |
| Same | DDR, concurrent DSP calls | 15.61 | 16.09 | 1/240 |
| Same | Per-pair lease, parallel preparation | 13.27 | 13.94 | 0/240 |
| Gloomwood 720p, controlled horizontal shift | Lease, serial preparation | 20.72 | 22.37 | 159/160 |
| Same | Lease, parallel preparation | 14.08 | 14.89 | 0/160 |
| Gloomwood reduced to 540p, controlled shift | Lease, parallel preparation | 12.67 | 13.41 | 1/192 |
| F1 720p, 32 real inputs | DDR, concurrent DSP calls | 18.26 | 19.17 | 512/512 |
| Same | Lease, parallel preparation | 15.68 | 16.40 | 18/512 |

The 720p shift was 0, 6, 12, 6 pixels. The 540p shift was 0, 5, 10, 5.
The side-3 unpack median dropped from 0.657 to 0.196 ms in separate runs
on the shifted input. The isolated FG cache comparison before vectorization
was 18.14 to 14.65 ms for serial DSP services, excluding CPU preparation.

[Raw F1 timings and build hashes](evidence/f1/) cover 16 loops of the same
32 inputs. Each jump from the last frame back to the first cost roughly
24 ms with the lease. **Two of 496 continuous pairs** missed. The full p99
was 24.23 ms. This points to work on large displacements and cuts. Avoid
tuning the estimator around this artificial discontinuity.

Eight warm-up midpoints from each mode-70 path had identical concatenated SHA-256
`cf07539dae78eb8bb6ac3e267be375f4f5dc50f8243ad809d4495e72d4415a42`.
RGB PSNR using pooled MSE against eight withheld 1080p frames was 25.171 dB,
versus 18.714 holding and 20.491 averaging the 1080p references. An earlier
320-pair run put mode 69 at 15.25 ms and 25.049 dB. This is a small motion
check. It says little about HUD stability, live jitter or whole-game quality.
