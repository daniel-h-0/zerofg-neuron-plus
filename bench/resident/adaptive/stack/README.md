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

Use Python 3.10 or newer and a C++17 compiler on Linux or WSL. Run from this directory with a sibling [ZeroSR](https://github.com/daniel-h-0/ZeroSR) checkout. For other layouts set `ZEROSR` to its absolute path. Use the mode 63 headers and the ZeroSR adapter from Arena 0.4.0 or newer for the full set.

```sh
python3 -B check.py --mode 63
python3 -B check.py --mode 62
python3 -B check.py --mode 61
python3 -B check.py --mode 60
```

[check.py](check.py) builds ZeroSR’s reference producer and the serial and pooled versions of [profile.cpp](profile.cpp). Each test renders the same input at ×2, ×3 and ×4. It checks the source order, output guards and exported motion, including the record produced before voting. The host tests compare against an adapter built with the same headers. The CSVs preserve a separate set of reference hashes.

| Estimator | Inputs | Expected outcomes |
|---|---:|---|
| [Mode 63](fixtures-63.csv) | 8 | 48 accepted, including both roll directions |
| [Mode 62](fixtures-62.csv) | 8 | 48 accepted, including a camera roll in both directions |
| [Mode 61](fixtures-61.csv) | 6 | 36 accepted |
| [Mode 60](fixtures.csv) | 6 | 34 accepted, 2 rejected |

Mode 60 produces a schedule-dependent result on the split fixture at ×3. Both implementations must refuse that export. The roll checks also reject a reversed motion field even when the pair checksums are correct.

Only the two roll records changed from mode 62 to 63. On those analytical fixtures, 95th-percentile error fell from 0.355 to 0.272 input pixels in both directions. Mode 63 peak errors were 0.420 and 0.367 pixels. Both records retained camera guidance. The 48 host submissions per mode matched the separate ZeroSR adapter.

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
