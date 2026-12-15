# ZeroSR motion export at 720p

[Neuron+](../../../../README.md) · [ZeroSR adapter](https://github.com/daniel-h-0/ZeroSR/blob/main/neuron_pair.h) · [Consumer tests](https://github.com/daniel-h-0/ZeroSR/tree/main/tools/diagnostics)

Neuron+ can export motion once per real frame pair, before it draws any intermediate frames. ZeroSR uses the record to initialize its own search. The test below measures when the record becomes available inside the estimator. Live transfer to a second processor remains untested.

## Mode 62 timing

The v73 simulator ran one 720p camera roll with four workers. At ×3, 50.6% of the simulated cycles were still available for voting and synthesis after the worker requested a cache flush. At ×4 the proportion rose to 58.1%. Both factors produced the same motion record.

| Factor | Pack and flush request, cycles | Record ready, M cycles | Pair complete, M cycles | Remaining | Change in total cycles |
|---|---:|---:|---:|---:|---:|
| ×3 | 86,313 | 6.808 | 13.774 | 50.6% | +0.85% |
| ×4 | 85,782 | 6.836 | 16.302 | 58.1% | +0.55% |

The [eight passes](timing-62.csv) use the whole-frame mode 62 implementation before the [two-layer sampling change](../../../../RESULTS.md). Each sequence runs with export off, on, on and off. The table averages the two enabled runs. The last column compares their mean with the two disabled runs. At ×4 the paired differences were 177,222 and 1,944 cycles. The sample is too small to estimate a general overhead.

The host precomputed the input checksums. Timing excludes the consumer, notification, visibility to another processor and presentation. A live implementation needs a completion signal after memory is visible, an identifier for each pair and a fence before slot reuse. A cache flush request alone does not establish any of those. Earlier [mode 60 timings](timing.csv) used other scenes and projector revisions.

## Mode 65 in ZeroSR

[ZeroSR Arena 0.7.0](https://github.com/daniel-h-0/ZeroSR/blob/arena-v0.7.0/tools/diagnostics/HISTORY.md#mode-65-and-arena-070) replayed the same real endpoints as the [Heel and Dive ×4 tests](../../../../docs/progress/README.md#mode-65-on-openmw). On Heel, two of five records changed from mode 64. ZeroSR gained 0.052 dB against the reduced 4K reference. On Dive, the interpolated images changed while all five records and every upscaled frame stayed identical. On a controlled roll (`--rolling --case 2`), switching to mode 65 cost 0.0021 dB over the final three views. These desktop replays exclude the cost of exchanging motion on a device.

## Mode 63 timing

On the same simulated roll, mode 63 made the record available about 1.3 million cycles earlier than the older mode 62 build. Most of the difference precedes packing, during camera search. The builds also differ in how they draw frames. The change in total cycles in the last column measures the cost of enabling export **within mode 63**.

| Factor | Pack and cache clean, cycles | Record ready, M cycles | Pair complete, M cycles | Remaining | Change in total cycles |
|---|---:|---:|---:|---:|---:|
| ×3 | 85,587 | 5.533 | 12.500 | 55.7% | +0.74% |
| ×4 | 85,585 | 5.534 | 15.008 | 63.1% | +0.55% |

The [eight simulator runs](timing-63.csv) use four workers, estimator headers `4c2371bc` and profiling harness `533dfc9f` from the research tree. Each factor used the same off, on, on, off order as mode 62. Export left the rendered frames unchanged. The motion record stayed the same across both factors and both enabled passes in each build.

The host matched the [roll fixture](fixtures-63.csv). The simulator differed from the host by one sixteenth of an input pixel in one signed component. Camera flags and endpoint checksums matched. The CSV repeats the record hashes on control rows for identification.

At ×4 the producer still had 9.47 million cycles of work after the cache clean. ZeroSR could use part of this interval if it can start before the last frame is drawn. The simulator did not run ZeroSR, measure its wake-up cost or account for contention. A consumer that waits for the full batch loses that opportunity.

## Host verification

Use Python 3.10 or newer and a C++17 compiler on Linux or WSL. Run from this directory with a sibling [ZeroSR](https://github.com/daniel-h-0/ZeroSR) checkout. For other layouts set `ZEROSR` to its absolute path. For mode 65 use the headers from this tree and the [Arena 0.7.0 adapter](https://github.com/daniel-h-0/ZeroSR/blob/arena-v0.7.0/neuron_motion.cpp). Older adapters accept fewer modes.

```sh
python3 -B check.py --mode 65
python3 -B check.py --mode 64
python3 -B check.py --mode 63
python3 -B check.py --mode 62
python3 -B check.py --mode 61
python3 -B check.py --mode 60
```

[check.py](check.py) builds ZeroSR’s reference producer and the serial and pooled versions of [profile.cpp](profile.cpp). Each test renders the same input at ×2, ×3 and ×4. It checks the source order, output guards and exported motion, including the record produced before voting. The host tests compare against an adapter built with the same headers. The CSVs preserve a separate set of reference hashes.

| Estimator | Inputs | Expected outcomes |
|---|---:|---|
| [Mode 65](fixtures-63.csv) | 8 | 48 accepted, same eight hashes as mode 64 with GCC and Clang |
| [Mode 64](fixtures-63.csv) | 8 | 48 accepted, same eight hashes as mode 63 with GCC and Clang |
| [Mode 63](fixtures-63.csv) | 8 | 48 accepted, including both roll directions |
| [Mode 62](fixtures-62.csv) | 8 | 48 accepted, including a camera roll in both directions |
| [Mode 61](fixtures-61.csv) | 6 | 36 accepted |
| [Mode 60](fixtures.csv) | 6 | 34 accepted, 2 rejected |

Mode 60 produces a schedule-dependent result on the split fixture at ×3. Both implementations must refuse that export. The roll checks also reject a reversed motion field even when the pair checksums are correct.

Only the two roll records changed from mode 62 to 63. On those analytical fixtures, 95th-percentile error fell from 0.355 to 0.272 input pixels in both directions. Mode 63 peak errors were 0.420 and 0.367 pixels. Both records retained camera guidance. The 48 host submissions per mode matched the separate ZeroSR adapter.

## Rotation tests

The [rotation scorer](turns.py) submits pairs of RGBA8 images to the host profiler. Only the scorer sees the camera geometry. Each seven-frame sequence exercises
×2, ×3, ×4, ×2, ×3, ×4 in that order. Each submission compares the
record to a canonical ×4 estimate and a nonuniform phase schedule.
The generated images must agree with motion export on and off. A missing camera guide leaves the corresponding
error fields empty. Inspect the flags as well as the error columns.

From this directory, use NumPy and a sibling ZeroSR checkout with [the rotation fixtures](https://github.com/daniel-h-0/ZeroSR/blob/main/tools/diagnostics/stack_check.py).
Choose new destinations. Only the last command retains any images,
about 39 MiB for a single reproduction.

```bash
python3 -B test_turns.py
export ZEROSR="${ZEROSR:-../../../../../ZeroSR}"
clang++-18 -O3 -march=native -ffp-contract=on -std=c++17 -pthread \
  -I../../../.. -I"$ZEROSR" profile.cpp -o profile
python3 -B turns.py ./profile turns.csv --modes 62 63 64
python3 -B turns.py ./profile one.csv --modes 62 63 64 --case rolling 22 --save replay
```

The CSV identifies both endpoints by SHA-256. Its record hash is for
the single submission, whose pair index is always one. Each saved
`mN.bin` concatenates six of these 7,392-byte ZSM1 records, changing
only the pair index to 1 through 6. The grid is 40 × 23, the direction
is current to previous and one unit is 1/16 of an input pixel. Each
site holds local x,y followed by camera x,y. Bit 0 enables the camera
and bit 1 enables local motion. A reset has flag 4 and no motion.
`input.rgba` contains seven real 1280 × 720 images. `ref.y` is seven
separately rendered monochrome 1920 × 1080 references for scoring.

The [68 route summaries](rotations-64.csv) use Clang 18 on x86-64 with the flags above and the headers in this build (research revision `7ba9e61e`). Six pairs per route covered 271,356
visible camera grid sites per mode. All 408 pairs had a camera guide
in each mode. No reset occurred and no visible site exceeded four
input pixels of error. The table summarizes one 95th percentile per
pair in input pixels, giving every pair equal weight.

| Mode | Records changed from previous row | Mean pair P95 | Worst pair P95 |
| --- | ---: | ---: | ---: |
| 62 | — | 0.12400 | 0.86624 |
| 63 | 120 | 0.12818 | 1.09605 |
| 64 | 1 | 0.12832 | 1.09605 |

The 290 px turn at 38° (`--case wide 13`) produced identical
records in all three modes. Its six P95 errors were 0.136, 0.102,
0.109, 0.148, 0.162 and 0.077 px. Independently exported records
agreed on all 1,224 coverage and error measurements. These continuous
sequences cannot measure missed cuts. Use the cut and still controls
in [check.py](check.py) as well.

Only the last pair of rolling case 22 changed between modes 63 and
64. The camera P95 rose from 0.10675 to 0.16430 px for that pair.
For the replay, copy the selected `mN.bin` to `motion.bin` alongside
`input.rgba`. Run the ZeroSR 15 Vulkan `lines2-bridge`, `lines3-bridge`
or `lines4-bridge` profile at full precision (32). Run the corresponding
profile without the suffix or motion file for independent motion.
The following SHA-256 values pin the exact replay.

```text
c1bba2120473943437894f5d4a1ab4447cb0c124f72f10b8dfdba33305f4f0ca  input.rgba
2c864c9c8c02320ffacdb9ee495a08f3d7cde7cdd036c1ca486fd9debe522abd  ref.y
bab46931046689edbeddacb5fa036202cea0af696662aec575083125c68846dc  m62.bin
e5e9fa410ca16a266d81f18917ce9d52f03506e19751636a5cf03c67f8829773  m63.bin
51f19d2a87a9e2dfab0a28c2cba84a261094e685e03de10d838d324e21893161  m64.bin
72f34b4de44d965cefe174fd46c173e7bef911e0cfc908d291156b33855428c4  ZeroSR15.z15
1839efae6619f1a815b934a9ae9db3f765f1043e7ba50b2ac3025fa94d80354c  vulkan/engine.h
```

In the research replay with software Vulkan on Linux, the first six RGB images matched
between modes 63 and 64 on all three profiles. The final image
shows a small loss versus 63 on all three. The table gives final
frame RGB PSNR in dB against the reference repeated over RGB. The
last two columns compare the 63 and 64 outputs in levels out of 255.

| Lines | Independent | 62 | 63 | 64 | Mean absolute difference | Peak |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 2 | 34.70765 | 34.95979 | 34.96036 | 34.95902 | 0.20871 | 26 |
| 3 | 34.54294 | 34.58166 | 34.59096 | 34.58592 | 0.06884 | 43 |
| 4 | 34.54228 | 34.54380 | 34.55178 | 34.54685 | 0.06844 | 53 |

For Lines 4 the mean over the last three images was 34.3200 dB
with 64, slightly below independent motion at 34.3227 dB. A small
guide error can still matter locally. This single selected path
tests sensitivity. It establishes neither an overall profile ranking
nor device timing.

See [the paired D3D11 check](https://github.com/daniel-h-0/ZeroSR/blob/main/tools/diagnostics/HISTORY.md) for an independent replay and a check of three successive history samples.

## Record format

[ZSM1](https://github.com/daniel-h-0/ZeroSR/blob/main/motion_pair.h) uses 7,392 little-endian bytes per pair. Frame A is older. Frame B is current. Both are tightly packed 1280 × 720 RGBA8.

- The eight 32-bit header words give the magic, width, height, pair index, flags, two FNV-1a input checksums and a reserved zero. Each isolated fixture uses pair index 1.
- The 40 × 23 grid starts at (16, 16) and advances by 32 input pixels. The partial last row is included.
- Each site stores four signed 16-bit components, local x and y followed by camera x and y. Vectors point from B to A in sixteenths of an input pixel. The camera projection is evaluated at time −1.
- Flags 1 and 2 select camera and local motion. A value of 3 enables both. Empty (0) and reset (4) records require a zero grid. Reset clears reconstruction history. Only real images enter that history.

## Simulator replay

Set `HEXAGON_SDK_ROOT` to a compatible Linux SDK with the v73 tools used by [the build](../../../../BUILD.md). Run from this directory. The temporary folder holds only the two real frames and the profiler’s scratch files.

```sh
set -eu
tmp=$(mktemp -d)
trap 'rm -f -- "$tmp/roll.rgba" && rmdir "$tmp"' EXIT
python3 -B pair.py "$tmp/roll.rgba" --make roll
for factor in 3 4; do
    PAIR_POOL=1 PAIR_PASSES=4 SIM_TIMING=1 bash profile.sh \
        "$HEXAGON_SDK_ROOT" "$tmp" "$tmp/roll.rgba" 0 1 "$factor" 62
done
```

The last four arguments select the zero-based input indices, factor and estimator mode. `PAIR_POOL=0` packs serially. `SIM_TIMING=0` runs the functional model. Compare cycles only with `SIM_TIMING=1`.

In the CSV files, `ready` is the end of refinement and cut detection, `pack` covers record construction and `clean` covers the flush request. `available` is measured from the beginning of the pair, as is `total`. The remaining fraction is `(plan + draw) / total`. The profiler checks the exported record against the serial implementation after timing.
