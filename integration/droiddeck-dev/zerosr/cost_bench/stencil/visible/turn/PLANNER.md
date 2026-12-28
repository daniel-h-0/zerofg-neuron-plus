# GPU frame scheduling

## Fast drop

The GPU compositor used the upper median of the last eight source
intervals, after at least four samples. At a 120 Hz refresh a sudden
30 to 60 Hz change then asked for three inserts four times, although
only one fit between source frames.

The optional trial applies one extra upper bound to `pair_capacity`.
Round the newest measured interval to the nearest display tick, reserve
one for the real picture and cap the existing request at the remaining
ticks. Keep the median, ring size, requested multiplier and every
existing phase, history and reset check. No phase is omitted from an
accepted group. This change leaves the inline pacer, GPU shaders and
Neuron+ untouched. It also leaves the slower recovery on a return to
30 Hz. One unusually early frame can cost one group some inserts.

The [build instructions](../../../../app/gpu/README.md) cover activation.
The build checks the resulting adapter source against the measured
5e3228a study and its byte-identical cc7a51d counterpart. The two
versions with or without panel instrumentation have distinct pins.
The paired GPU probe compiled with the changed adapter. Its receipt
matched the compositor and rejected a missing or changed choice.

### Corrected Android link evidence

The first cross-base table reused 5e3228a objects stored under two
different stage labels. On 28 December we rebuilt both private Android
compositors from Git with the current overlay, without panel diagnostics.
Each source archive matched the corresponding retained tar byte for
byte. The independent stock references differ. `plan_abi.py` checks the
revision in the archive, its full hash, the build receipt and the
compositor before comparing every defined dynamic name and type.

Each build passed the stock ABI and C++ runtime checks. Relinking the
same compositor objects with the ordinary, joined, Whole, Eco,
experimental camera and current dispatch engines retained all names
and types. Fast drop preserved that set on each base. The resulting
counts are 1,472 on 5e3228a and 1,453 on cc7a51d. These are comparisons
within each current overlay. The earlier cc7a51d compositor with 1,451
exports predates the cut and nearest batch entry points and the
changed plain-batch signature. See `plan-abi.json`.

To repeat the table, retain a fast-drop native build and a directory
of the six matching control links per base. Use their labels in
`plan_abi.py` as file names with the `.so` suffix. Run the stock
comparison against each matching app library and runtime separately.

```bash
python3 -B plan_abi.py "$LLVM_NM" --5e3228a "$NATIVE_5E" "$LINKS_5E" \
    --cc7a51d "$NATIVE_CC" "$LINKS_CC" | cmp - plan-abi.json
python3 -B test_plan_abi.py
```

## Controlled time

`planner.py` extracts the measured adapter functions, retains the exact
inline timing code and substitutes a synthetic clock for `now_ns`.
The harness simulates successful history commits, completion observations
and ideal display feedback on an anchored grid. It exercises ring limits
0 through 3 and multipliers 2 through 4 on implicit and paced routes.
All 2,784 schedules of 96 groups passed. Across 30 and 40 Hz exact,
alternating ±1.1 ms and sinusoidal ±1.05 ms cases, fast drop requested
the target count from the first measured interval. The 30 to 60 and
40 to 60 steps both dropped at once. It never increased the request.
A separate half-interval spike exposed the intended tradeoff. It lowered
that one request and restored the next. The original stayed constant.

This checks request counts independently of pacing. The inline pacer
can choose fewer slots under jitter. At 40 Hz with a four-frame limit
and alternating jitter, one controlled grid left 42 of 96 groups short
despite a constant two-slot capacity.

## Android offscreen evidence

The [changing-angle source](WORKER.md) was reused unchanged. The two
arms shared one optimized GPU engine without the camera experiment,
one Android adapter and one display clock configuration. Only the
adapter capacity calculation differed. Each driver ran four fresh
processes, ABBA on system and BAAB on Turnip. Each process ran four
24-group trains using implicit phases, then the same trains with the
production inline pacer and readiness code. All 1,536 planned groups
were submitted whole and completed, with the same forced-control CRCs
before and after each process. Each timed train also read its final
group after the last fence. The source sequence and all phase choices
were validated. No game, display, swapchain or scanout was measured.

| Route during 60 Hz section | GPU inserts | Median due-to-fence ms | Worst ms | Past 16.67 ms |
| --- | ---: | ---: | ---: | ---: |
| System implicit | 32 → 16 | 13.79 → 6.70 | 21.95 → 8.63 | 8 → 0 |
| Turnip implicit | 32 → 16 | 8.69 → 5.44 | 15.90 → 6.48 | 0 → 0 |
| System paced | 18 → 16 | 6.81 → 6.66 | 16.28 → 8.64 | 0 → 0 |
| Turnip paced | 18 → 16 | 5.31 → 5.27 | 11.25 → 6.51 | 0 → 0 |

Each row covers 16 groups per build. Both drivers and both modes
requested exactly one insert for all eight faster periods on each
repeat. On returning to 30 Hz both arms requested one insert for the
next three periods before recovering to three.

The other trains alternated ±1.1 ms at nominal 30 Hz ×4, 40 Hz ×4
and 40 Hz ×3. All 288 implicit candidate groups matched capacity and
had no count changes. The original initially over-requested 40 Hz ×4
for three groups per process. Neither arm ever overran these periods.

| Paced jitter, groups below target out of 48 | 30 Hz ×4 | 40 Hz ×4 | 40 Hz ×3 |
| --- | ---: | ---: | ---: |
| System | 9 → 4 | 4 → 7 | 8 → 7 |
| Turnip | 5 → 5 | 8 → 2 | 8 → 8 |

These explicit plans used a synthetic 120 Hz vsync grid and measured
offscreen fence delays. Different issue timestamps can fall on different
sides of a vsync boundary. No completed group was later than its own
first planned output. The table measures scheduling shortfalls and
does not establish onscreen delivery. `plan-device.json` retains both
per-run schedules, over-period counts, misses against the actual next
scheduled source interval and planned target ages.

## Optional completion of paced groups

The inline clock rounds both endpoints to vsync. Even with a correct
capacity, a slightly early endpoint can eliminate an insert. The second
trial acts after the standard early-frame hold and before placement.
At least two inserts must fit the request and image ring. The latest
source interval must be within a quarter refresh of the corresponding
whole ratio and the typical interval within an eighth. A hold is
allowed only when one more refresh completes the group, with no late
feedback on the preceding real frame, no prior hold and no increase in
the latency cap. The planner still uses the original readiness margin,
phase placement and history. The derived clock belongs to the
compositor translation unit. The original header and all other engines
keep their own timing.

The instrumented adapter and clock in the three harnesses reproduce
the tested sources byte for byte. The build checks both the staged
engine and the bridge routing the call exclusively through the paced
inline GPU path. A separate receipt pins each selected mechanism.

Four fresh private native builds and GPU probes covered fast drop
and combined scheduling on both bases. The builds retained every
export in the corrected table. All four probe programs were identical
apart from the linker's 20-byte build ID. The probe contains the GPU
adapter. It verifies the choice of clock in the compositor receipt but
does not run the clock. The offscreen scheduling harness runs it.

To compare the builds in `plan-pair.json`, use staging directories
containing both `native` and `gpu`. Keep the paired stock and runtime
checks in the build scripts enabled.

```bash
python3 -B plan_pair.py "$NDK_LLVM_BIN" --5e3228a "$DROP_5E" "$PACED_5E" \
    --cc7a51d "$DROP_CC" "$PACED_CC" | cmp - plan-pair.json
```

### Controlled timing and cost

A paired sweep varied 16 clock offsets, 7 source rates from 30 to
120 Hz, 3 multipliers and 11 patterns. Each of 3,696 cases observed
192 groups per clock after priming. This isolates the timing adjustment
on the original capacity code. It reduced short groups in 264 cases
and increased them in none. In one 45 Hz ×4 sinusoidal case the number
of insert-count changes rose by one. Mean extra planned real-frame age
was 0.198 ms over the full sweep. The worst mean increase on any one
schedule was 7.422 ms and the largest peak increase was 8.333 ms.
Large jitter, late feedback and sustained overload can still skip
inserts. See `plan-clock.json`.

### Paired Android measurements

The source, optimized engine and 1080p harness were unchanged. On both
drivers we ran two fresh processes for each arm, reversing order on
Turnip and again for the second round. In the two-arm study the
isolated timing change reduced short groups on the paced jitter trains
from 19 of 288 to zero. With the original capacity it still requested
too many inserts after the rate jump, and 40 Hz ×4 schedules still
changed insert counts. See `plan-even.json`.

A second study compared the current engine, fast drop alone and fast
drop with complete paced groups. All 12 processes finished 2,304
groups in total.

| 120 Hz grid, implicit capacity | Current | Fast drop | Combined |
| --- | ---: | ---: | ---: |
| System 60 Hz section, median due-to-fence ms | 12.75 | 6.74 | 6.68 |
| System past 16.67 ms, of 16 | 8 | 0 | 0 |
| Turnip 60 Hz section, median due-to-fence ms | 8.83 | 5.22 | 5.23 |
| Turnip past 16.67 ms, of 16 | 0 | 0 | 0 |

| Short paced groups, of 48 per row | Current | Fast drop | Combined |
| --- | ---: | ---: | ---: |
| System 30 Hz ×4 | 6 | 7 | 0 |
| System 40 Hz ×4 | 7 | 5 | 0 |
| System 40 Hz ×3 | 5 | 8 | 0 |
| Turnip 30 Hz ×4 | 6 | 5 | 0 |
| Turnip 40 Hz ×4 | 7 | 4 | 0 |
| Turnip 40 Hz ×3 | 7 | 0 | 0 |

Across the six paced jitter cases the short-group count went from 38
to 29 to zero. Combined, all 576 jitter groups on implicit and paced
routes matched target with no count changes. Every paced jitter group
in that arm was ready by its first planned output. The biggest increase
over the current arm in median planned target age was 3.45 ms and the
biggest peak increase was 5.58 ms. On return to 30 Hz the three-period
recovery lag remained. See `plan-join.json`.

These are complete submissions and fence times on an offscreen
renderer, measured against a simulated refresh grid. The comparison
does not measure game input latency, compositor latching or actual
display scanout. The extra planned latency is why the combined option
is separate from fast drop and remains off by default.

## Reproduction

Use the [signed adapter and engines](WORKER.md) and the same
`clip-1080.gz` and `sweep.json` in `SWEEP`. Use external scratch
directories. Run builds and matrix sweeps under the host slot allocator.
The hardware script stays with the private device coordinator. The
scorer verifies the eight-process manifest and each input and run.

```bash
set -eo pipefail
python3 -B planner.py "$ADAPTER" "$WORK/host" "$WORK/matrix" > "$WORK/matrix.csv"
sha256sum "$WORK/matrix.csv"
python3 -B planner.py "$ADAPTER" "$WORK/host" "$WORK/plan-vk" --existing "$SWEEP"
python3 -B planner.py "$ADAPTER" "$WORK/android" "$WORK/plan-arm" --existing "$SWEEP" --ndk "$ANDROID_NDK_HOME"
python3 -B plan_score.py "$FAST_DROP_RUN" | cmp - plan-device.json
python3 -B test_plan.py
```

For the two additional studies retain the same anchors and sweep.
Use `--trial even` to build the isolated hold and `--trial join` to
include fast drop and the combined arm. Keep output directories fresh.

```bash
python3 -B alignment.py "$ADAPTER" "$WORK/host" "$WORK/clock" | cmp - plan-clock.json
for trial in even join; do
    python3 -B planner.py "$ADAPTER" "$WORK/android" "$WORK/$trial-arm" --existing "$SWEEP" \
        --trial "$trial" --ndk "$ANDROID_NDK_HOME"
done
python3 -B plan_score.py "$EVEN_RUN" --trial even | cmp - plan-even.json
python3 -B plan_score.py "$JOIN_RUN" --trial join | cmp - plan-join.json
```

The controlled CSV SHA-256 is
`58f05c0561bbc2d35e21f69cb431d95ce57b2163a01d350045e746807c9c86c0`.

[Timing with camera continuation](continuation/PACED.md) checks the same
planner with an additional camera workload, identifies every period with
insufficient supply and separates completion from the modeled latch lead.
