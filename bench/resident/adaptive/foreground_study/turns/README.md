# Rolling camera tests

Render turns with camera yaw, roll and slight pitch over procedural
surfaces. Some clips add a separately moving object, translucent patterns,
slats or a stationary patterned strip. The camera projection samples the
nearest texel, wrapping at the texture edge. When the camera looks past
the accessible plane, a translating pattern fills that part of the frame.
The withheld targets use the same renderer and evenly spaced times.

The full schedule produces 1,941 target pictures at each height. Every
seed represents one independent pair with a gap of two to four frames.
Reversing a sequence swaps endpoints and reverses its targets. A half
turn rotates every picture by 180 degrees. A mirror reflects horizontally.

| Series | Inclusive seeds | Orientations | Targets per height |
|---|---|---|---:|
| short | 0–191 | normal, reverse | 762 |
| wide | 0–127 | normal, turn, reverse | 726 |
| known | 180–255 | normal, reverse, mirror | 453 |

## Frozen stress selection

Crown selects 12 changed pairs from the normal short and wide series.
At each height and factor the foreground repair had to change every
intermediate picture. Sort by total changed pixel positions across
those pictures, breaking ties by series and seed. Take the lower median
and the maximum. The chosen packets were fixed before timing them. They
test demanding cases and cannot establish typical cost or frequency.

Generate six pairs at a time from the workspace root. Python 3.11+ and
a C++17 compiler are required. The default compiler is `g++`. A different
math library or floating point contraction can change edge samples. The
renderer checks each Crown packet against `crown.json` before saving it.

```sh
study=bench/resident/adaptive/foreground_study
python3 "$study/turns/test_turns.py"
env THOR_JOBS=1 python3 "$study/turns/turns.py" \
    720 "$data/turns-720" --crown
env THOR_JOBS=1 python3 "$study/turns/turns.py" \
    1080 "$data/turns-1080" --crown
```

Use an existing private working directory as `data` and a fresh output path
for each run. For other samples, replace `--crown` with e.g.
`--series wide --seeds 1 33 --orientation turn`. Generate large sweeps in
small batches to limit disk usage. Each 1080p interval uses up to 42 MB.

Each `gapN.json` points to chronological RGBA8 files. Pass the matching
gap and a reference adaptive tree to the [foreground scorer](../README.md).

```sh
env THOR_JOBS=1 python3 "$study/run.py" \
    "$prior" "$data/turns-1080/gap4.json" "$data/turns-1080-4.csv" --gap 4
```

`receipt.json` lists each parameter tuple and both input digests. The
parameters are seed, horizontal travel, roll, layer variant and gap.
The endpoint hash covers A then B. The packet hash covers one byte each
for gap and seed, both endpoints, then all targets in chronological order.
Only the scorer uses targets. The worker receives the two endpoints.

## Coupled yaw and roll with equal endpoints

Two real pictures cannot identify the path of the camera between them.
[paths.py](paths.py) reproduces a specific ambiguity using the zero-pitch
subset and no foreground. In one path the yaw and roll angles each vary
linearly. In the other a single rotation axis connects the two poses by
quaternion spherical interpolation. Both paths keep the exact endpoint
arithmetic of [render.cpp](render.cpp). The extra transform lives in a
temporary copy and runs only at intermediate times. Changes to the source
or the [packet hashes](paths.json) require review before reuse.

The development and held sets have six and eight coupled pairs per
height, respectively. The held set is separate from development. Neither
set is new independent footage. Check every packet, then optionally
write chronological files in the foreground scorer format. The
`arguments` array gives seed, travel, roll and gap. Keep both alternatives
for each seed together when computing statistics.

```sh
study=bench/resident/adaptive/foreground_study
python3 "$study/turns/test_paths.py"
for h in 720 1080
do
    for set in development held
    do
        env THOR_JOBS=1 python3 "$study/turns/paths.py" "$h" "$set"
    done
done
env THOR_JOBS=1 python3 "$study/turns/paths.py" 720 held \
    --output "$data/coupled-720"
```

### Endpoint-only correction rejected on 28 December 2026

The mode 70 scalar worker used one fresh pair at a time. Test a
correction only with a valid, continuous projected camera and a guided
general rotation. Exclude cuts, partial and rim fits, overlays, foreground
and rejected regions. Require ratio below 0.30, relative below 0.52 and
`0 < X*Qx + Y*Qy <= 5*(X*X + Y*Y)`. Here X and Y are fitted center travel
and Qx and Qy the two fitted curvature components. For the correction
set the existing acceleration change to
`2*roll/width * (-Y, X, 0, 0, -Qy, Qx, 0, 0)` before rendering each phase.
The half correction scales this change by one half.

The same reconstructed bytes were scored against both hidden paths.
At the two heights together, 10 development pairs with 22 intermediate
pictures and 14 held pairs with 27 intermediate pictures met the gate.
Pool all RGB channels for mean absolute error. A severe pixel has at
least one absolute channel error of 64 or greater.

| Set | Path | Original mean | Half | Full | Original severe | Full severe |
|---|---|---:|---:|---:|---:|---:|
| Development | Separate angles | 16.212 | 11.910 | 8.318 | 2,613,202 | 741,483 |
| Development | Fixed axis | 7.364 | 12.408 | 16.774 | 583,514 | 2,798,069 |
| Held | Separate angles | 14.471 | 10.439 | 8.255 | 2,460,068 | 726,691 |
| Held | Fixed axis | 6.881 | 10.821 | 15.069 | 538,672 | 2,618,600 |

Both correction strengths traded errors between the paths. The experiment
therefore leaves the ordinary two-picture worker unchanged.

## Native image sequences

The [Station replay](station/README.md) checks history, motion and edit
decisions across 54 chronological sequences, including 384 independently
rendered 1080p targets. Its packet hashes are shared with the GPU route.

## Independent turns with foreground objects

The challenge schedule adds 96 endpoint pairs at each height. It covers
four foreground layers (slats, translucent, wide and small), ×2/×3/×4,
both horizontal directions and all four orientations. That gives 192
target pictures per height. No parameter tuple repeats the earlier
schedule. The renderer is shared, so the test cannot establish accuracy
on unseen games.

`challenge.py` checks the schedule and the ordered packet digests. For each
pair the `source_sha256` entry covers gap, seed and all original rendered
images. The `packet` entry covers the transformed endpoints followed by
the intervening pictures. With `--compare` it builds two separate mode 70
host workers and an independent scorer. The workers see the gap, A and B
with no prior history. Only the scorer receives region labels and hidden
pictures. Use full adaptive trees with their corresponding parent engine
files, the same host compiler as the [device replay](../device/README.md)
and a new output path on every run. Omit `--compare` to verify only the
fixture and its digests.

```sh
study=bench/resident/adaptive/foreground_study
python3 -B "$study/turns/test_challenge.py"
for h in 720 1080
do
    env THOR_JOBS=1 python3 -B "$study/turns/challenge.py" \
        "$h" "$data/challenge-$h" --compare "$old_adaptive" "$new_adaptive"
done
```

`changes.csv` includes every phase of a pair if any output byte changed.
Alpha must agree. Zones 0 through 3 are the whole picture, moving object,
stationary strip and remaining background. The overlaid strip takes
precedence wherever it obscures the object.

- `changed`, `added` and `fixed` count changed pixels, new severe errors
  and removed severe errors respectively. Severe means an absolute
  difference of at least 64 in any RGB channel.
- `rgb`, `temporal` and `gradient` sum absolute error across RGB channels
  as signed changes from the first worker. `severe`, `flicker` and
  `edges` give the corresponding changes in severe counts. A negative
  delta means fewer errors.
- A temporal difference compares the error at a pixel with its previous
  value. Include both real endpoints, whose errors are zero. Attribute
  the final transition to the last generated phase.
- A spatial gradient compares the pixel with its left or upper neighbor.
  Assign each edge to the region of the current pixel. Split `gradient`
  and `edges` into `inside` and `internal` for two changed endpoints and
  `cross` and `boundary` for just one. Use the actual output differences
  after every veto. A stationary pixel can still see a changed neighbor
  or a changed preceding phase. Count these differences in the totals.

## Released Cycles turbine motion

Each of the pan, walk and still cameras has 24 native 1152 × 648
frames at 30 Hz. Native and reference are separate passes. Both
endpoints and every hidden target come from the same pass. The host
centers each image without rescaling on a 1280 × 720 canvas. The
64-pixel side bars and 36-pixel top and bottom bars are opaque black.
Their contents contribute to the motion search. The scores exclude
the bars and count any changed padding or alpha separately.

The schedule uses successive endpoints at 2, 3 or 4 times the target
stride, which is 1, 2 or 4 frames. The clock receives the rounded
source interval in nanoseconds. Each rate starts a new history. The
solver sees only the real endpoints, elapsed time, output count and
slot number. It never receives depth, motion vectors or a hidden target.

From this folder, use Python 3.10 or newer with NumPy and zstd. Set
`cache` to the released Cycles-v2 directory containing
`turbine-{pan,walk,still}/{native,reference}/truth.rgba.zst`.
The [reference preflight](../device/README.md) must pass first.

```bash
export OPENBLAS_NUM_THREADS=1 OMP_NUM_THREADS=1
python3 -B -m unittest test_turbine
out=$(mktemp -d)
python3 -B turbine.py "$cache" "$out/records"
../device/reference.sh -std=c++17 -Wall -Wextra -Werror -DRESIDENT_HEIGHT=720 \
    -I../.. station/generate.cpp -lz -o "$out/generate"
python3 -B turbine_replay.py "$cache" "$out/records/packets.json" \
    "$out/scores.csv" --executable "$out/generate"
```

The packet SHA-256 is
`84c1b3788874f72d22fd85dd58103e0ad64c12a0cbd3d60a3fafe17ca9ba5b02`.
The decoded sources are pinned in `turbine.py`. Each row includes
the endpoint CRCs, full predicted RGBA SHA-256 and model state. Severe
means at least one RGB channel missed by 64 or more on a 0–255 scale.
The spatial and temporal gradient errors compare signed differences.
The temporal sum includes both transitions to the real boundaries.

Fjord, Ridge and Inlet matched all per-phase output hashes and camera
state fields in the scalar replay. The common result spans 222 pairs
and 384 phases. Each row below covers 64 phases. All 384 phases kept
the padding and alpha exact. There were no cut decisions.

| Camera | Pass | RGB MAE | Severe pixels | Severe temporal differences | Severe spatial differences |
|---|---|---:|---:|---:|---:|
| Pan | Native | 9.4101 | 2,905,438 | 4,993,731 | 2,778,781 |
| Pan | Reference | 9.0819 | 2,792,292 | 4,799,536 | 2,445,253 |
| Walk | Native | 16.7551 | 6,097,251 | 10,144,494 | 4,011,812 |
| Walk | Reference | 16.2847 | 5,947,215 | 9,892,679 | 3,617,491 |
| Still | Both, separately | 0 | 0 | 0 | 0 |

The shared [diagnostic solver](station/generate.cpp) changed only its
compile-time height check. The 1080-only source SHA-256 was
`c5ab3f8b67de1b159e898e4463b7fc4ed807611c92ddfa1174ea8ceb7bd78f53`.
The two-height version is
`25873ce26ae64b1f5baac1cf0bb9d734aefa331412d240e791175d462fd74187`.
The host replay does not exercise the vector-only subroutines on Thor.

## Continuous 120 Hz camera controls

Coast shares one 200 ms motion across three cadences. All 25 native
RGBA frames are rendered independently. At 60 Hz ×2 use every second
tick as an endpoint for 12 successive pairs. At 40 Hz ×3 and 30 Hz ×4
use every third and fourth tick for eight and six pairs. This makes
26 pairs and 46 hidden outputs per scene and height. Reuse the last
real B as the next A. Reset only on a new cadence, clock test or scene.
The solver gets no hidden frames, motion, lens or object data.

All four scenes use the same optics as [the short renderer](render.cpp)
with `time = (tick - 12) / 2`. Clear is an unobstructed turn. Block
adds a moving rectangle and stationary lettering. Slats and rails use
a moving comb over different backgrounds and a patterned overlay. Every
pair is continuous. A detected cut in any scene is an error. These are
procedural controls and include difficult synthetic textures. Beyond the
renderer’s forward projection limit it switches to its original moving
board. Even the clear scene includes yaw, roll and a small pitch term.

Use GCC with the single-profile compile below. An earlier shared renderer
changed tick zero on the rails and block sequences through constant
folding. The SHA-256 over all 25 full images per sequence must match
[the pinned values](coast.py). Do not replace a mismatched hash. Compile
the worker separately with the [reference flags](../device/README.md)
and keep every test file in a fresh private directory.

```bash
python3 -B -m unittest test_coast
out=$(mktemp -d)
for h in 720 1080; do
    flags=(-std=c++17 -Wall -Wextra -Werror "-DRESIDENT_HEIGHT=$h")
    for profile in clear:195 block:15 slats:211 rails:207; do
        g++ "${flags[@]}" -O3 "-DCOAST_PROFILE=${profile#*:}" coast.cpp \
            -o "$out/coast-$h-${profile%:*}"
    done
    g++ "${flags[@]}" -O3 coast_score.cpp -o "$out/coast-score-$h"
    ../device/reference.sh "${flags[@]}" -I../.. station/generate.cpp -lz -o "$out/generate-$h"
done
python3 -B coast.py "$out" "$out/clear.csv" --scenes clear
python3 -B coast.py "$out" "$out/edges.csv" --scenes slats rails block
python3 -B coast_summary.py "$out/clear.csv" "$out/edges.csv"
```

### Recorded controls on 28 December 2026

The two CPU runs keep the same source order and frame history. The
first uses no source interval. The second supplies the frame period
in integer nanoseconds. The full-image MAE includes every phase at that
cadence. Count severe RGB, temporal and spatial errors at a maximum
absolute channel error of at least 64. Temporal cost includes the first
real-to-generated and final generated-to-real transitions. Each error
is measured against the corresponding native transition.

| Scene | Height | Wrong cut pairs / phases | Changed phases with clock | RGB MAE ×2 | RGB MAE ×3 | RGB MAE ×4 |
|---|---:|---:|---:|---:|---:|---:|
| Clear | 720 | 0 / 0 | 24 | 5.368 | 6.093 → 5.615 | 7.344 → 6.210 |
| Clear | 1080 | 0 / 0 | 24 | 5.747 | 6.982 → 5.860 | 9.322 → 6.936 |
| Block | 720 | 0 / 0 | 9 | 8.010 → 7.798 | 11.271 → 10.861 | 16.270 |
| Block | 1080 | 2 / 5 | 10 | 8.915 → 8.316 | 18.046 → 17.215 | 25.158 |
| Slats | 720 | 6 / 18 | 2 | 17.392 → 17.117 | 26.762 | 47.049 |
| Slats | 1080 | 10 / 26 | 1 | 23.890 → 23.587 | 43.353 | 51.594 |
| Rails | 720 | 7 / 18 | 0 | 19.598 | 41.722 | 47.305 |
| Rails | 1080 | 12 / 29 | 0 | 33.250 | 55.017 | 51.696 |

On clear, the clocked acceleration term activated at source pairs 2 to 7
for ×3 and 2 to 5 for ×4, numbering from zero. Every hidden phase of
those pairs changed. Neither the first two pairs nor any ×2 pair on
clear changed. Across all scenes, 70 of 368 hidden phases changed.
None of those 70 became worse in whole-frame absolute or severe totals
for RGB, temporal differences or spatial gradients. This does not
exclude local losses. The clock alone did not repair a false cut.

The CPU CSV SHA-256 values for these controls are

- Clear `460a9caedc2956d396121a9da6e3bca6c3bc072ca660c6c59824ca7f75e037b5`
- Other three scenes `0d1d39d24a0c220c5b99779877c9482a0eec97a47ce2cabbefdc0fe31c7110ad`

### Replaying the supported source clock

The original two-cache timing probe calls `zfn_generate` without a
source clock. Its default-cache calls form the control here. The
companion uses `zfn_open_clocked(..., 0)` and
`zfn_generate_clocked` on the same default cache. The owner only
accepts the ordinary cache layout when the source-clock capability
is requested. Do not request pair cache in this probe. The owner,
its opening checks and the worker are unchanged. There is no clock
change in the stock app.

Build the earlier clear sequence and `clear.csv` first. From this
folder the following recreates the private expectations and a separate
replay client in scratch. The two endpoint archives were byte-identical
across both kits. The manifests pin these two measured builds only.

```bash
python3 -B -m unittest test_coast_check
python3 -B coast_kit.py "$out" "$out/clear.csv" "$out/controls"
patch --batch --fuzz=0 -o "$out/clock.cpp" ../device/replay.cpp <coast_clocked.patch
link=$(realpath ../../../present/link)
bash "$link/build_inline.sh" "$out/client" timing
ndk="$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/linux-x86_64/bin"
"$ndk/aarch64-linux-android33-clang++" -std=c++20 -Wall -Wextra -Werror -O2 \
    -fPIE -DRESIDENT_HOST_ONLY -DZFN_PAIR_TIMING -I "$link" "$out/clock.cpp" \
    "$out/client/timing/libzfn.a" -pie -static-libstdc++ -landroid -llog -lz -o "$out/probe"
```

Use the [ordinary standalone replay preparation](../device/README.md)
for the workers. Each arm uses its own stock standalone owner and
worker files. In each height directory use the matching archive as
`sequence.gz`. The four invocations use `sh run.sh HEIGHT ARM 7 1 sequence`,
with `prior` and `candidate` at 720 and 1080. The controller verifies
the kit hashes and keeps the phone logs outside this tree. No game,
display or timing instrumentation runs in the host verifier. Given the
four clocked logs in `logs`, run

```bash
python3 -B coast_check.py check "$out/controls/clocked.json" "$logs"/*.log \
    --samples 7 --reserve-ms 2 --csv "$out/default.csv" --pairs "$out/pairs.csv" \
    --queue "$out/queue.csv" \
    --expected-sha256 a1b2ac3e8b15c7f1fd438e42199bd2263ddc03c5e83a5594ac6567a0dcce6535
```

The verifier rejects mixed arms, second-cache records, partial logs,
wrong endpoint decisions, different output CRCs and inconsistent stage
durations. It reproduced all 728 calls, 184 phase checksums and 1,456
serialized cost records at 0 and 2 ms reserve. Both workers agreed with
the clock-specific host controls. The clock changed 24 of 46 phases
at each size, exactly the exposures for which the host recorded active
acceleration. The first two pairs after every reset were unchanged.

Each entry below compares unclocked → clocked **Inlet** calls in ms on
the default cache. Each cadence has seven first-pair calls after reset.
The subsequent groups include 77 calls for ×2, 49 for ×3 and 35 for ×4.
These are service durations after the untimed correctness pass. They
exclude owner creation, transfers, waiting for source frames and display.
The client supplies uniform source timestamps but submits calls back to
back, without sleeping for the frame period.

| Height | Source | First pair p50 | Later p50 | Later p95 | Later peak |
|---|---|---|---|---|---|
| 720 | 60 ×2 | 5.272 → 5.253 | 5.262 → 5.250 | 5.570 → 5.571 | 5.671 → 6.247 |
| 720 | 40 ×3 | 7.207 → 7.165 | 7.578 → 7.606 | 8.629 → 8.914 | 8.794 → 9.056 |
| 720 | 30 ×4 | 9.798 → 9.775 | 10.043 → 10.416 | 12.209 → 12.691 | 12.219 → 12.754 |
| 1080 | 60 ×2 | 10.002 → 10.029 | 9.660 → 9.680 | 12.745 → 12.766 | 12.971 → 12.860 |
| 1080 | 40 ×3 | 14.675 → 14.668 | 15.323 → 16.021 | 16.577 → 17.364 | 16.652 → 17.457 |
| 1080 | 30 ×4 | 20.230 → 20.341 | 18.697 → 19.961 | 21.377 → 22.695 | 21.380 → 23.098 |

Restricting to the 42 active ×3 calls and 28 active ×4 calls per height,
the median of matched changes by pair and repetition was +0.278 and
+0.582 ms at 720 and +0.705 and +1.294 ms at 1080. The 1080 drawing
stage accounted for +0.643 and +1.267 ms. All calls kept 2 ms spare
on this motion, including the controls. The timing arms ran separately.
These measurements do not establish 120 Hz delivery or a bound for
harder camera motion.

Kit SHA-256

- Unclocked `443db90c772a468a76eb3c1b6eabd8756e9297efb6b845b6ff62cc64276818a5`
- Default clocked `b674687f0b9caee320b434ccff280cb3daa07874bdc63fa22409fe60dea3556d`
