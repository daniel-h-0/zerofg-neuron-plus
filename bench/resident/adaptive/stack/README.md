# ZeroSR motion export at 720p

[Neuron+](../../../../README.md) · [ZeroSR adapter](https://github.com/daniel-h-0/ZeroSR/blob/main/shared_motion/neuron_pair.h) · [Consumer tests](https://github.com/daniel-h-0/ZeroSR/tree/main/tools/diagnostics)

Neuron+ can export motion once per real frame pair, before it draws any intermediate frames. ZeroSR uses the record to initialize its own search. The timing tests measure when the record becomes available inside the estimator. Live transfer to a second processor remains untested.

## Timing and real endpoints

Modes 70 and 71 change midpoint synthesis. Across eight cases, three factors and serial and pooled execution, both matched mode 69's real-frame motion records. To repeat this check, select 70 or 71 with `--mode`. An older adapter that supports 69 is sufficient for the reference side.

Mode 69 applies the clock when drawing intermediate images. It exports the same real motion records as mode 68 on all eight [fixtures](fixtures-63.csv). The [ZeroSR host check](https://github.com/daniel-h-0/ZeroSR/blob/arena-v0.10.0/check_neuron_pair.cpp) also compares fresh estimates with timed renders reusing an input across six consecutive turns. It confirms that the clock changes generated pixels while endpoint records still match. [Upscaler results](https://github.com/daniel-h-0/ZeroSR/blob/arena-v0.10.0/tools/diagnostics/HISTORY.md#mode-69-and-camera-rolls) include two cases where independent motion does better.

## Camera rolls at 720p

[Per-phase CSV](rolls-68.csv) · [Scorer](rolls.py) · [ZeroSR results](https://github.com/daniel-h-0/ZeroSR/blob/70adffdccdafbe4a72a6a3db39e9bf0c3f5519b1/tools/diagnostics/HISTORY.md#modes-66-to-68) · [OpenMW comparisons](../../../../docs/progress/turns/README.md)

The desktop replay used 46 fixed indices in each of two suites. These 92 cases are a subset of the 924 available rotations. Every turn has a known focal length and rotates at constant angular speed. The grid covers eleven fields of view from 35° to 172°. The second suite samples deterministic random orientations. The renderer sees only the two input images. The scorer constructs intermediate reference images independently along the shorter rotation arc.

| 92 rotations, 172 generated images per mode | Mode 66 | Mode 67 | Mode 68 |
|---|---:|---:|---:|
| Camera / local / reset records | 87 / 1 / 4 | 92 / 0 / 0 | 92 / 0 / 0 |
| Mean absolute RGB error | 5.13444 | 3.07001 | 3.07001 |
| Left and right outer eighths | 5.52862 | 3.51455 | 3.51455 |
| Pixels off by ≥64 in any channel | 2,020,433 | 427,982 | 427,982 |
| Both endpoints visible | 3.89596 | 2.70447 | 2.70447 |
| One endpoint visible | 8.76810 | 2.80945 | 2.80945 |
| Neither endpoint visible | 27.84979 | 26.78781 | 26.78781 |

Mode 67 lowered the mean error on 24 images and raised it on four. The remaining 144 images matched. Mode 68 reproduced all 172 mode 67 images and all 92 records. Grid case 24 accounts for a large part of the gain. A 32.66° roll at an 85° field of view triggered a reset in mode 66. Mode 67 recovered the turn and lowered midpoint error from 47.435 to 6.164. Excluding all three phases of that case, mean error fell from 4.399 to 3.022. The largest regression was 0.00035 levels on random case 32, phase 1. This sample measures controlled rotation, with no independently moving objects or real game UI.

Each factor uses every interior phase. Each image counts once. Count motion records once per case, since the CSV repeats them for each phase. For a visibility group, divide its total absolute RGB sum by three times its pixel count. When neither input sees the ray, the renderer has no direct sample for that region. The endpoint errors are in 720p pixels. An empty field indicates missing guidance.

### Reproduce the 92 rotations

Use this directory with a sibling [ZeroSR checkout](https://github.com/daniel-h-0/ZeroSR/blob/70adffdccdafbe4a72a6a3db39e9bf0c3f5519b1/tools/diagnostics/stack_check.py). The recorded run used Clang 18.1.3, Linux x86-64, NumPy 2.3.0 and the Neuron+ sources at `mode-68-gallery`. Host executable SHA-256 was `da62a452c367a2364c51f886204616d83659060628fdede6918ea65baff91137`. Compiler and CPU differences can affect floating-point results.

```bash
set -e
out=$(mktemp -d)
export ZEROSR="${ZEROSR:-../../../../../ZeroSR}"
clang++-18 -std=c++17 -O3 -march=native -ffp-contract=on -pthread -Wall -Wextra -Werror \
  -I"$ZEROSR/shared_motion" -I../../../.. profile.cpp -o "$out/profile"
python3 -B -m unittest test_rolls test_turns
ids=(0 1 2 3 8 10 14 18 24 32 45 54 69 74 85 95 97 107 112 119 122 126 130 131 132 154 160 180 202 208 211 242 245 258 260 272 290 321 333 349 353 364 370 381 390 395)
for suite in grid random; do
  OPENBLAS_NUM_THREADS=1 python3 -B rolls.py "$out/profile" "$out/$suite.csv" \
    --suite "$suite" --modes 66 67 68 --case "${ids[@]}"
done
```

Omit `--case` and its indices for the full suite. Use `--factor 4` to override the rotating schedule. The host profiler accepts an optional new output path after the repeat count. It writes RGBA8 phases after the schedule and record checks. The scorer retains the CSV and uses temporary files for one case at a time. These tests provide no device timings.

## Mode 66 export

Mode 66 changes how Neuron+ draws an intermediate frame after motion export. Run `python3 -B check.py --mode 66` with the updated ZeroSR adapter and the environment below. GCC and Clang 18 each accepted all 48 combinations and reproduced the [eight expected records](fixtures-63.csv). This checks the desktop handoff. The [generated frames](../../../../docs/progress/seams/README.md) can still change.

## Mode 65 in ZeroSR

[ZeroSR Arena 0.7.0](https://github.com/daniel-h-0/ZeroSR/blob/arena-v0.7.0/tools/diagnostics/HISTORY.md#mode-65-and-arena-070) replayed the same real endpoints as the [Heel and Dive ×4 tests](../../../../docs/progress/README.md#mode-65-on-openmw). On Heel, two of five records changed from mode 64. ZeroSR gained 0.052 dB against the reduced 4K reference. On Dive, the interpolated images changed while all five records and every upscaled frame stayed identical. On a controlled roll (`--rolling --case 2`), switching to mode 65 cost 0.0021 dB over the final three views. These desktop replays exclude the cost of exchanging motion on a device.

The [92-route rotation test](#mode-65-rotation-results) separates errors in the exported motion from errors in the final image. The [Gale crops](https://github.com/daniel-h-0/ZeroSR/blob/main/docs/progress/gale/README.md) show a one-frame difference at a leaf edge. The [occlusion test](https://github.com/daniel-h-0/ZeroSR/blob/main/tools/diagnostics/OCCLUSION.md) isolates the background when a moving object disappears.

## Mode 62 timing

The v73 simulator ran one 720p camera roll with four workers. At ×3, 50.6% of the simulated cycles were still available for voting and synthesis after the worker requested a cache flush. At ×4 the proportion rose to 58.1%. Both factors produced the same motion record.

| Factor | Pack and flush request, cycles | Record ready, M cycles | Pair complete, M cycles | Remaining | Change in total cycles |
|---|---:|---:|---:|---:|---:|
| ×3 | 86,313 | 6.808 | 13.774 | 50.6% | +0.85% |
| ×4 | 85,782 | 6.836 | 16.302 | 58.1% | +0.55% |

The [eight passes](timing-62.csv) use the whole-frame mode 62 implementation before the [two-layer sampling change](../../../../RESULTS.md). Each sequence runs with export off, on, on and off. The table averages the two enabled runs. The last column compares their mean with the two disabled runs. At ×4 the paired differences were 177,222 and 1,944 cycles. The sample is too small to estimate a general overhead.

The host precomputed the input checksums. Timing excludes the consumer, notification, visibility to another processor and presentation. A live implementation needs a completion signal after memory is visible, an identifier for each pair and a fence before slot reuse. A cache flush request alone does not establish any of those. Earlier [mode 60 timings](timing.csv) used other scenes and projector revisions.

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

Use Python 3.10 or newer and a C++17 compiler on Linux or WSL. Run from this directory with a sibling [ZeroSR](https://github.com/daniel-h-0/ZeroSR) checkout. For other layouts set `ZEROSR` to its absolute path. For mode 69 use the [Arena 0.10.0 adapter](https://github.com/daniel-h-0/ZeroSR/blob/arena-v0.10.0/neuron_motion.cpp). For modes 67 and 68 use [the updated adapter](https://github.com/daniel-h-0/ZeroSR/blob/70adffdccdafbe4a72a6a3db39e9bf0c3f5519b1/neuron_motion.cpp). For mode 66 use the [Arena 0.9.0 adapter](https://github.com/daniel-h-0/ZeroSR/blob/arena-v0.9.0/neuron_motion.cpp). For mode 65 use the headers from this tree and the [Arena 0.7.0 adapter](https://github.com/daniel-h-0/ZeroSR/blob/arena-v0.7.0/neuron_motion.cpp). Older adapters accept fewer modes.

```sh
python3 -B check.py --mode 71
python3 -B check.py --mode 70
python3 -B check.py --mode 69
python3 -B check.py --mode 68
python3 -B check.py --mode 67
python3 -B check.py --mode 66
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
| [Modes 67 and 68](fixtures-63.csv) | 8 each | 48 accepted per mode and compiler, same eight hashes as mode 66 with GCC and Clang |
| [Mode 66](fixtures-63.csv) | 8 | 48 accepted, same eight hashes as mode 65 with GCC and Clang |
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
  -I../../../.. -I"$ZEROSR/shared_motion" profile.cpp -o profile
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

## Mode 65 rotation results

[92 route summaries](rotations-65.csv) · [Per-frame software Vulkan scores](replay-65.csv) · [ZeroSR D3D11 scores](https://github.com/daniel-h-0/ZeroSR/blob/main/tools/diagnostics/HISTORY.md#mode-65-turns-and-openmw)

The default run still tests 68 fixed turns. Add `--changing` for another 24 paths with acceleration, braking, reversals and varying roll. Using the [host profiler built above](#rotation-tests), run these from the stack directory. Each output must be new.

```bash
python3 -B turns.py ./profile compare.csv --changing --modes 64 65
python3 -B turns.py ./profile reverse.csv --case changing 7 --modes 64 65 --save reverse
```

Selecting a changing case also enables the new set. Each row gives the relative rotation for that pair. If shift is zero, `curve` holds the focal length. The scorer projects a separate set of visible rays for each step. Render the entire sequence to get the texture that the estimator saw.

### Camera motion

These desktop measurements use the mode 65 producer from `50207fba`, the changing-turn fixture from ZeroSR `e0f4852e` and the Clang 18 options above. Every pair with a valid camera guide contributes one 95th percentile error in 720p pixels. A reset leaves the error empty.

| Paths | Mode | Guides / pairs | Visible samples | Mean pair P95 | Worst pair P95 |
|---|---:|---:|---:|---:|---:|
| 68 fixed | 64 | 408 / 408 | 271,356 | 0.12832 | 1.09605 |
| 68 fixed | 65 | 408 / 408 | 271,356 | 0.12743 | 1.09605 |
| 24 changing | 64 and 65, each | 143 / 144 | 113,967 | 0.14349 | 1.95402 |

Nine records changed on eight fixed paths. Eight pair P95 values improved. Wide case 8, pair 4 worsened by 0.0053 pixels. No visible site exceeded four pixels. All 144 changing records matched across modes. **Both modes reset on the final pair of changing case 7**, even though the turn was continuous. Its first five pairs supplied a guide. Check the reset count before comparing motion errors.

### Upscaled frames

The [replay file](replay-65.csv) contains only the eight fixed paths with changed records. It uses the Linux software Vulkan engine and model identified in [Rotation tests](#rotation-tests), with full precision. Mode 0 means independent ZeroSR motion. Average the seven full-frame RGB PSNR scores per sequence, including the shared first frame, then give each sequence equal weight. Higher is better.

| Profile | Independent dB | Mode 64 dB | Mode 65 dB | Change from mode 64 |
|---|---:|---:|---:|---:|
| Lines 2 | 33.97012 | 34.00936 | 34.00830 | −0.00106 |
| Lines 3 | 34.00006 | 34.07590 | 34.07457 | −0.00133 |
| Lines 4 | 33.92612 | 33.97154 | 33.97018 | −0.00135 |

The largest drop in all three profiles occurred on rolling case 2, pair 3. Swapping only this record lowered Lines 4 from 37.5818 to 37.5378 dB. The 32-pixel grid improved from 0.1705 to 0.0893 pixels at P95, but the consumer’s refined four-pixel field worsened from 0.2482 to 0.3221. Keep both measurements when evaluating changes to motion refinement.

The producer used for the replay preceded the final overlay changes. All 96 motion records across the eight paths and both modes were checked against the final survey. Input and reference hashes also match the [D3D11 study](https://github.com/daniel-h-0/ZeroSR/blob/main/tools/diagnostics/motion-65.json). That study used a later upscaler. These results do not establish live transfer or device timing.

### Reproduction hashes

SHA-256 with the native Clang 18 build. The two exported streams in the reversal case match byte for byte.

```text
9f725e71e6d39a32b6c8de9a38e20ea0597279c40c24de77e9fce5dd0c643f88  compare.csv
b752e99588c067ba1b43f08842a9a1418cdb0277662fd9f9a0050ca470df2988  reverse/input.rgba
b61cf1c116be3d635347cbaf9631f323b79ab42abfb48304d316490b96e85eee  reverse/ref.y
fd8e829fd33125a622b637d66c1bd892b698ef7adb16cf19f8b56a574b5beb68  reverse/m64.bin
fd8e829fd33125a622b637d66c1bd892b698ef7adb16cf19f8b56a574b5beb68  reverse/m65.bin
```

## Record format

[ZSM1](https://github.com/daniel-h-0/ZeroSR/blob/main/shared_motion/motion_pair.h) uses 7,392 little-endian bytes per pair. Frame A is older. Frame B is current. Both are tightly packed 1280 × 720 RGBA8.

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
