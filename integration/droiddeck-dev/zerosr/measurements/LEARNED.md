# What the learned history filter changed · 25 December 2026

The [26 December comparison](CONTINUOUS.md) includes the subsequent
spatial models, a wider range of sizes and a separate AA test.

**The biggest gain over Lab 13 was steadier motion with jitter.**
The [first continuous models](ZERO13.md) got most of their gain on a
single frame. A [small network](../temporal_bench/TRAINING.md) added to
the compositor now decides how much history, interpolation and spatial
detail to mix at each pixel. Both processors use it. This page fixes
the comparison at `879166dd`, before the follow-up on overlay edges.
There is no frame generation in these tests.

## Same processor, same input, physical Thor

These are equal-weight means against **dd-zero-13** on the same three
sequences as the [original comparison](ZERO13.md#same-device-same-input-same-processor).
Each pair has identical input, motion, IDs and 64-sample truth. Negative
values are reductions in luma RMS error and in the RMS change of error
along reference motion. Detail is the change in reference-aligned
high-frequency contrast, in percentage points. Higher contrast can
coexist with worse motion. The NPU column compares actual HTP output on
both sides, including the release's exact-ratio networks where applicable.

| Route vs 13 | Input | Image error | Motion error | Detail |
|---|---|---:|---:|---:|
| GPU vs Lite | Single sample | −3.28% | −1.77% | +1.14 |
| GPU vs Full | Single sample | −2.69% | −1.07% | +0.69 |
| NPU vs NPU | Single sample | −7.17% | −7.12% | +0.44 |
| GPU vs Lite | Four phases | −3.58% | −7.67% | +1.64 |
| GPU vs Full | Four phases | −2.92% | −6.93% | +1.47 |
| NPU vs NPU | Four phases | −6.30% | −11.79% | +1.93 |

Single-sample output was byte-identical to the first continuous models
on all three inputs per route. The profiles use 10% sharpening on
GPU and 0% on NPU. With both old and new set to zero the GPU still cut
image and motion errors by 2.88% and 1.72%, losing 0.38 points of detail.
Zero and 20% gave the same single-frame pixels on Full and the old NPU.
The legacy spatial-only draw goes straight to the Grid reconstruction.
All jittered comparisons use 20% on both builds.

**Where to look.** On the 720p town turn, jittered GPU cut the two errors
by 6.05% and 12.91% over Full and gained 3.31 points of detail. NPU cut
them by 10.15% and 16.30% and gained 7.81 points over 13's NPU. In the
540p forest, GPU tied Full on image error (+0.035%) and cut motion error
by 3.20%. NPU improved both errors but lost 4.28 points of detail.
On the 1365 × 767 strafe both new routes improved all three measures.
The GPU and NPU models also ran one pixel either side of 960 and 1280
at the same height. At 720p the average of the two neighbours had over
4% higher image error than 1280 on both old routes in both modes.
The corresponding gaps were under 0.5% in single-sample mode and under
1.3% with jitter on the continuous models. The same bound need not hold
for every scene or for motion error.

## What the temporal stage contributes

On the laptop, three cameras crossed with eight sizes give 24 pairs.
GPU ran the Vulkan shaders. NPU used the quantized C++ reference with
complete responses. The common reference in these tests is **Grid Full**.
The last two rows compare a route **to itself without jitter**, including
the different display sharpening in its two profiles.

| Jittered output vs reference | Image error | Motion error | Detail | Lower motion |
|---|---:|---:|---:|---:|
| GPU vs Full | −2.76% | −7.23% | +1.75 | 23/24 |
| NPU vs Full | −5.04% | −10.02% | +2.30 | 24/24 |
| GPU vs first continuous GPU with jitter | −1.07% | −6.20% | +0.05 | 24/24 |
| NPU vs first continuous NPU with jitter | −1.08% | −6.81% | −0.72 | 24/24 |
| GPU vs single-sample GPU | −1.00% | −6.41% | −2.03 | 21/24 |
| NPU vs single-sample NPU | −0.09% | −5.07% | −1.28 | 22/24 |

Foliage shows the trade particularly well. Compared to jittered Full,
GPU and NPU reduced foliage motion error by 9.62% and 13.22% and gave
up 1.43 and 2.68 points of detail. A separate set of 16 motion tests
with the revised renderer reduced image / motion errors by 2.47% /
3.37% and 4.88% / 6.93% vs Full. Use `host.motion` for this set.
The pilot `host.sets.test` predates the fix to the stop-and-go camera.

## Where the game captures disagree

**Keep the single-frame choices available and make jitter explicit.**
In eight recorded Skyrim and Ace Combat 7 clips, resampling into a new
sequence with four phases raised image error by 5.23% on GPU and 6.33%
on NPU compared to single-sample. Frame-change error rose 13.52% and
14.60%. Only two clips improved on each route. Against the *first*
jittered models, the share of detailed tiles losing over 12 contrast
points relative to their single-frame counterpart fell from 12.28% to
4.45% and from 10.95% to 3.65%. There is still a cost to accumulating
already filtered imagery.

These are [second-generation inputs](../temporal_bench/real.py). Recenter
each frame of a capture using its phase. Make 852 × 480 inputs by
sampling with and without offsets. Target the same 1280 × 720 recentered
picture each time. Score frames 14 onward in five 40-frame and three
64-frame clips. Use (R + 2G + B) / 4 for luma and successive error
differences in screen space, since game motion is unknown. Measure detail
per 40 × 40 tile with reference high-frequency energy over 1. The target
can contain aliasing and blur from the capture.

A different check replays six *original* jittered AC7 bursts at 1080p.
Five have aircraft pixels with a strong four-phase cycle. From frame 16,
mean absolute luma change there fell from 0.920 on Full to 0.537 / 0.543.
Changes over eight codes fell from 1.40% to 1.13% / 1.17%. Repeating four
frames also reduced large changes on the jet and forest loops. Two other
loops got slightly worse. These are stability checks without a truth
image. They do not measure detail recovered in gameplay.

[Phase faults](../temporal_bench/slip.py) on 39 recordings produced 14
wrong votes in 1,749 with correct labels on both Full and continuous GPU.
With labels suddenly one, two or three frames ahead at frame 18, the
counts out of 1,320 per offset were 52 / 51 / 57 on Full and 56 / 40 /
61 on continuous GPU. Neither catches every phase change.

### Follow-up on overlay edges

Checking [the adjacent cell](../temporal_bench/TRAINING.md#what-the-shader-sees)
at the end of a static stroke reduced motion error in the HUD mask
by another 9.40% on GPU and 9.61% on the NPU reference over the 24
crossed cases. Both improved in every case. Across the entire picture
the reductions were 1.01% and 1.09%. The 48 single-frame outputs were
unchanged. On the six original AC7 bursts, resampling the result at
the clock's source positions cut mean absolute error from 5.33 to
5.11 on GPU and 5.33 to 5.10 on the NPU reference. The GPU pilot at
720p on the Thor took 2.210 ms, compared to 2.197 ms before this change.

## Cost and delivery

Median ms at a requested 60 source frames/s, DD-Turnip 1.9.0, GPU
observed at 615 MHz, fixed 1920 × 1080 output. NPU entries give GPU work /
HTP execution. They overlap. HTP omits transfers and display. The NPU
route buffers one frame. See [release costs](ZERO13.md#jittered-replay-cost)
for the historical timings.

| Source | GPU single | NPU single | GPU jitter | NPU jitter |
|---|---:|---:|---:|---:|
| 960 × 540 | 0.82 | 0.66 / 1.41 | 1.76 | 1.57 / 1.41 |
| 1280 × 720 | 1.06 | 0.75 / 2.09 | 2.20 | 1.85 / 2.05 |
| 1365 × 767 | 1.13 | 0.79 / 2.38 | 2.35 | 1.97 / 2.37 |
| 1918 × 1078 | 1.73 | 1.07 / 4.62 | 3.59 | 2.88 / 4.59 |

A second run requested 120 source frames/s. Each number below is the
count of **matching corrections applied** after 120 warm-up submissions,
out of 480, using the same replay binary. The serial path waits for the
whole draw. Early submission can signal the worker as soon as the input
is ready, while display work continues.

| NPU input | Serial, shared | Early, CPU copy | Early, shared |
|---|---:|---:|---:|
| 720p single | 478 | — | 480 |
| 720p jitter | 478 | — | 480 |
| 1918 × 1078 single | 465 | 428 | 478 |
| 1918 × 1078 jitter | 35 | 224 | 475 |

The serial near-native jitter run completed **479** jobs but applied only
**35** in time. The early shared path completed 480, missing five. All
timed 60 Hz runs matched every response. These are offscreen results with
a free GPU and NPU. Game load, frame generation and scanout are outside
the test. No installed build or saved settings changed.

## Evidence and limits

[Scores and hashes](evidence/temporal/learned.json) extend the
[fixed release evidence](evidence/temporal/zero13.json). Follow the same
[alignment and scoring procedure](ZERO13.md#protocol-and-evidence).
Check exact source and correction IDs, including the predecessor of the
first scored frame. Use the [replay switches](../temporal_bench/README.md)
for early submission and actual delivery. The
[tests](../tests/quality/test_zerosr_learned_evidence.py) check the
release digest, coverage, mode pairing, archive denominators and means.

One repeatability limit concerns the **desktop** Full comparator. Eight
replays on the same 720p forest input gave different hashes with up to 85
codes of local channel difference across a small number of pixels. Image
RMS varied by at most 0.0002 in the repeat checks. The continuous GPU
and Lite gave stable hashes in six repeats in both modes. Use the release
readback for pixel comparisons. The cause of the desktop variation is open.
