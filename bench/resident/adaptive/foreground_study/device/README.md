# A/B replay through the resident owner

This is an offline builder and an Android shell client. The only generated
inputs are synthetic. The client speaks the same owner protocol as the
presenter and reads the actual returned hardware buffers. No display, service
manager or network listener is involved. The Android executable has no scalar
worker implementation. The host-only client double in `fake.hpp` exercises
equivalent control flow to produce a separate set of output checksums.

## Build

Use Linux with a C++17 host compiler, Clang, zlib development headers and
Python 3. The host CPU must support fused multiply-adds. `CXX` builds the
input factories. `reference.sh` builds the independent replay with
`REFERENCE_CXX` (default `clang++`), native instructions and contraction
within a single expression. Keep fast math disabled. `build.sh` and
`../check_padding.sh` run `check_projection.cpp` to catch incompatible
arithmetic. For a separate scoring run, set `CXX` to the absolute path
of `reference.sh` after verifying this preflight. The general study
keeps its original host arithmetic unless explicitly overridden.

For the Android client set `ANDROID_NDK_HOME` to a Linux NDK with API 33.
The optional standalone workers also require the Hexagon SDK supported by
`resident/build.sh`. Use the same target and cache settings as the owner to
be tested. Keep inputs, output, temporary files and logs in private scratch.

The archived comparison used workspace worker `806edb4c`. For a fresh
comparison use the public pre-review baseline below, and record the revision
with your results. Set `data` to a new private directory and `sdk` to the
local Hexagon SDK. Run from the Neuron+ repository root.

```sh
export TMPDIR="$data"
r=bench/resident
mkdir "$data/ref"
git archive cc0a281a12727f14d68441f9b4e51e6ecdfcfa69 -- "$r" rpc bench/dma_handle.hpp |
    tar -xf - -C "$data/ref"
before="$data/ref/$r"
after="$PWD/$r"
dev="$after/adaptive/foreground_study/device"
```

For a scalar check alone, use the three-argument form. The script requires a
new output path. Do not run it inside either source tree.

```sh
env THOR_JOBS=1 \
    bash "$dev/build.sh" "$before" "$after" "$data/check"
```

For a full kit, supply two worker directories. Each must contain
`{720,1080}/{owner,libresident_skel.so}`. These can be verified extractions
from packages or standalone builds made as follows.

```sh
for arm in prior candidate; do
    if [ "$arm" = prior ]; then src="$before"; else src="$after"; fi
    for h in 720 1080; do
        RESIDENT_ARCH=v73 RESIDENT_HEIGHT=$h RESIDENT_WORKER_ONLY=1 \
        env THOR_JOBS=1 \
            bash "$src/build.sh" "$data/$arm/$h" "$sdk" || exit 1
    done
done
env THOR_JOBS=1 \
    bash "$dev/build.sh" "$before" "$after" "$data/replay" \
    "$data/prior" "$data/candidate"
```

The builder compares the reconstructed yaw scenes against the synthetic
renderer, generates both bottom-strip references, checks the four host logs
and writes the SHA-256 of `kit/SHA256SUMS`. Only `$data/replay/kit` is a
device payload. Verify the manifest against the host digest independently
before using it.

## Run and check

Use only under the device owner's guard with the NPU Kit already running.
Run as shell in the verified private directory. Stop on any failure, including
a refused start. Do not retry, change system settings, restart services or
substitute another backend. Each command needs a separate stdout log. This
order alternates the first arm by size. The last arguments set the warm
sample count and the performance corner.

```sh
sha256sum -c SHA256SUMS || exit 1
sh run.sh 720 prior 11 1 || exit 1
sh run.sh 720 candidate 11 1 || exit 1
sh run.sh 1080 candidate 11 1 || exit 1
sh run.sh 1080 prior 11 1 || exit 1
```

On the host run the following with the four captured stdout logs.

```sh
python3 "$dev/report.py" --reference-dir "$data/replay/host" LOG1 LOG2 LOG3 LOG4
```

The report rejects failed or incomplete runs and unequal sample counts.
The optional `--reference-dir` also requires matching CRC32 for all 234 full
output images. Complete historical sets of 114 (before lattices) and 162
(before stripes) remain readable. CRC32 is a comparison aid. Payload verification uses SHA-256.

A separate [matched endpoint test](../joint/README.md#private-shell-witness)
uses the same client and workers with a private sequence file. That run carries
a per-pair input interval. Its default `sequence` command omits split requests.
For the separate `sequence-progressive` command, use the checker’s
`--progressive` option. Keep these logs separate from the regular tests.

The regular test runs mode 70, four workers, cache flags 3 or 18 and a fixed
16,666,667 ns input interval. Requests start at sequence 0. Two owner sessions
exercise unsplit and progressive delivery. Each timed case first runs once
with readback outside the timing sample set. The split callback copies the
released plane and overwrites it with poison before requesting the tail.
Later timed calls omit readback and poisoning. The first-reply timestamp is
taken at callback entry. Owner times cover RPC work, and round-trip times also
include socket and client overhead. Warm repeats of one pair cannot establish
paced delivery, scanout, game frame rate or power use.

* Both two-plane custom quarter schedules should disagree with the unsplit
  prior. The three-plane nonuniform schedule must match. Every candidate
  split must match, including alpha, and the tail must preserve the poison.
* Both workers must reproduce the truly translating checkerboard. Only the
  prior should damage the stationary checkerboard.
* Both workers already clip the final 1080p strip. A mixed-motion scene
  reaches this code through the normal mode 70 analysis. The host redraws
  only the affected taps using both an eight-row center and an incorrect
  sixteen-row center. The correct redraw must be byte-identical to the
  original output and the two references must differ. The client compares
  the bottom eight rows against each.
* The yaw sweep checks a still and a moving shaded object, then probes
  beyond the original four-pixel fit range. The `sway` rows contain RGB MAE
  for the whole image, interior and left and right neighborhoods, whole and
  interior counts of pixels missing any channel by at least 64, then the
  count of alpha errors. Inspect failures and regressions on individual
  displacements. Improved average error can hide a damaged edge.

* The lattice cases superimpose a period-34 moving pattern in a fixed
  aperture over an independently moving backdrop. The edit control changes
  the backdrop between endpoints. The host and client generate this image
  directly without media. Check whole-image and aperture-edge MAE and severe
  counts, along with the cut bit. A cut control has no unique target so
  compare its decision and checksum against the prior. The same applies to
  ×4 where a displacement of −16 pixels and a displacement of +18 pixels
  produce identical endpoints but different midpoints.

* The stripe cases cover full-width rows and full-height columns at ×2,
  ×3 and ×4. The ×3 controls include a mask with two missing or added
  pixels, a period-15 alias and a covered cut. The candidate must reduce
  both whole-frame error and severe counts at least fourfold on every
  row target, avoid losing on the columns and preserve all ambiguous and
  edited outputs. A covered cut still missed by both workers remains a
  miss.

## Lattice replay on the Thor, December 27 UTC

The standalone v73 workers (skeleton SHA-256 prefixes `2306821c3cf4e316`
for 720 and `fa80f744fee00912` for 1080) matched all 162 scalar checksums
with the same owners as the panel run. RGB MAE is in 8-bit levels. Owner
time is the median in ms over 11 warm requests per pair. The ×3 rows list
the first and second intermediate images separately.

| Height | Gap | Prior MAE | Candidate MAE | Prior severe | Candidate severe | Prior ms | Candidate ms |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 720 | ×2 | 3.114 | 0.095 | 7,737 | 375 | 3.798 | 3.112 |
| 720 | ×3 | 24.813 / 24.897 | 0.114 / 0.116 | 234,233 / 235,084 | 398 / 383 | 5.764 | 3.882 |
| 1080 | ×2 | 3.157 | 0.079 | 17,083 | 555 | 8.316 | 5.323 |
| 1080 | ×3 | 25.523 / 25.518 | 0.114 / 0.115 | 544,676 / 544,575 | 597 / 565 | 12.139 | 6.962 |

The ambiguous ×4 retained the prior output, including large errors, and
cost 0.230 ms more at 720 and 0.557 ms more at 1080. Neither worker detected
the edit behind the pattern. All edit outputs were unchanged. The additional
search cost up to 1.263 ms at 720 and 0.894 ms at 1080. This run also
confirmed correct progressive delivery and bottom-row clipping. The prior
custom quarter schedules each missed 94,850 pixels at 720 and 171,081 at
1080. Both candidate schedules matched the unsplit images.

## Panel timing on the Thor, December 27 UTC

In a v73 standalone run with the same owners throughout the optimization
and the same panel fixtures as above, the new detector removed all 69,632
damaged interior pixels per resolution across the fixed-panel phases.
The translating control stayed exact. All 114 frame checksums matched the
scalar runs. These are median owner times in ms over 11 warm requests,
relative to the prior worker. The candidate includes the four independent
scan bands, HVX prefilter and copy shortcut for unchanged spans.

| Height | Panel | ×2 prior | ×2 candidate | ×4 prior | ×4 candidate |
| --- | --- | ---: | ---: | ---: | ---: |
| 720 | Fixed | 2.582 | 2.783 | 4.111 | 4.325 |
| 720 | Moving | 2.605 | 2.595 | 4.126 | 4.121 |
| 1080 | Fixed | 5.479 | 5.862 | 8.950 | 9.271 |
| 1080 | Moving | 5.486 | 5.621 | 8.930 | 8.990 |

This isolates the scroll path. Other code in the same test workers was
experimental. The candidate skeleton SHA-256 prefixes were
`eb216d5e0abc5b19` at 720 and `ea600dfee3e5972b` at 1080. Remeasure the
complete worker after any packaging, compiler or policy changes.

### Overlay word boundaries

The high words of each overlay group are reserved for neighbor flags
populated only by `spread()`. Before that call, an extended lookup must
agree with the ordinary lookup inside the picture. An HVX group can
include part of the next group and wrap back to its first column. Keep
the non-owned words clear, including on the final short row.

Run `bash ../check_padding.sh "$sdk" "$scratch"` from this directory with
a host compiler and the QuRT simulator installed. Set `SIM_ARCH=v81` for
the second architecture. `HEXAGON_BIN` may point at the toolchain wrappers.
No input captures are required. The v73 check detected the unmasked tail
in both builds before the fix. Both v73 and v81 then agreed with the
host lookups on 46 and 68 group rows at 720p and 1080p respectively.

## Full-width stripe checks, December 27 UTC

The first new 1080p v73 build (`e4dd7857add15a38`) disagreed with the host
on both ×3 phases and the first two ×4 phases of the row sequence. It took
the interior HVX path in the last rolling window because its bottom test
ignored the first global row. Treating padded pixels as actual foreground
observations reproduced all four CRCs in a scalar replay. The new boundary
test failed on the old v73 path and passed with the corrected dispatch.

The host comparison uses the same `806edb4c` reference as the other
standalone probes. Guarding the hidden background separately reduced
severe errors on the three ×4 row phases from 92,591 to 15,007 at 720p,
and from 206,043 to 32,083 at 1080p, compared to the axis fit alone.
The masked backdrop is inferred from nearby lines. Content hidden in
both endpoints can still be wrong.

Run `bash ../check_padding.sh "$sdk" "$scratch"` here to test the
rolling boundary, stationary lettering, integer-only gap fill and
negative controls. The host and both QuRT targets (v73 and v81) passed
these checks at both heights. Check device logs against the matched
host directory separately. The score gate by itself missed the first
mismatch.

Both corrected v73 skeletons (SHA-256 prefixes `531a0ca25b08d189`
at 720 and `fa5f8e55f99fb37c` at 1080) passed against their own
host replays on the Thor. This covered 58 output phases per arm at
720 and 59 per arm at 1080, including the prior arm. All 234 CRCs
agreed. The 1080 row sequence returned `87a08c61` and `3422d2a7`
at ×3 and `80316472`, `cd1d23cf` and `37f1e730` at ×4. The manifest
SHA-256 was `0ba6c84dd7a632ad7171e062288e079f6aec356a7781de1553d55f7dc9f59dea`.

The corrected ×4 row path cost 24.817 ms at 1080 versus 19.921 ms
for the prior arm. These are owner medians over 11 warm requests
using identical endpoint pairs. The corresponding measurements were
9.393 versus 12.660 ms at ×2 and 13.772 versus 17.502 ms at ×3.
The 720 ×4 measurements were 11.078 versus 11.030 ms. The later
worker reuses the verified masks to reduce the cost of finding
fully hidden samples. Check that the CRCs still match before comparing
times. These owner measurements exclude presentation and scanout.

### Mask reuse and camera edge vote, December 27 UTC

The revised 720 and 1080 v73 skeletons (`87f0ffd035263f73` and
`567cd30f10a6a03e`) changed neither the inputs nor the owner or
client binaries. The new kit manifest SHA-256 was
`50a666edd85fd1f20dcc71ff4625bd6ffc8b9e66be9a065add7efeb253fc9f7b`.
The matched host run and the second physical run preserved every one
of the 234 preceding CRCs. A separate host comparison with the preceding
worker found zero changed pixels on 144 textured stripe targets and 132
lattice, edit and stripe targets. Host, v73 and v81 padding and visibility
checks passed at both heights.

| Height | Motion | Prior owner ms | Revised owner ms |
|---|---|---:|---:|
| 720 | Rows ×2 | 10.010 | 3.065 |
| 720 | Rows ×3 | 11.389 | 4.371 |
| 720 | Rows ×4 | 11.036 | 4.666 |
| 1080 | Rows ×2 | 12.647 | 6.261 |
| 1080 | Rows ×3 | 17.522 | 8.064 |
| 1080 | Rows ×4 | 19.904 | 10.053 |
| 720 | Sway +14 | 5.471 | 5.946 |
| 1080 | Sway +14 | 10.606 | 10.807 |

The table uses 11 warm requests per input and arm, with `806edb4c`
as the prior worker on the same run. The speedup applies to the
stripe path. The large independent motion still has a measurable cost.

The separate 720 sequence manifest SHA-256 was
`60324cbe1363115a3cab94c7180800b1b81cf941293ed2bf9184781ddd053ac6`.
The endpoint pairs came from `b_walk_r1`, frames 12 and 16, and
`live_s100`, frames 27 and 30. Both requests used a 60 Hz input
cadence. All ten phase CRCs agreed across the scorer, the host
client and the physical buffers. Neither caller reported a cut.

| Pair | Revised phase CRCs | Prior owner ms | Revised owner ms |
|---|---|---:|---:|
| Walk ×4 | `7c8d9c8d` `353dcce5` `9675e548` | 11.718 | 9.590 |
| Turn ×3 | `59d8260f` `b26a3c08` | 16.470 | 15.371 |

This checks two specific clipped camera trajectories. Host comparisons
and remaining failures are described in the [foreground study](../README.md).

### Stationary strips and exact projection, December 27 UTC

The standalone v73 workers at `05363898` (SHA-256 prefixes
`9144433cd95f9102` and `50b8abeec0c6325a`) reproduced all 234 standard
output CRCs across 720 and 1080. The kit manifest SHA-256 was
`239d71a84ccbe83602e497a26e7ff277c0ad38683a89cef0704b0186f32a4234`.
The twelve additional 720 pairs compare to `e6967426` with kit digest
`98838b76aecfa7134b888dd1385e206b21e41c4a0e5254a394406791c613cecf`.
Seven pairs changed output. The largest additional median owner time was
0.220 ms over 11 warm requests per pair and arm. See the
[recording results and counterexamples](../README.md#stationary-strips-in-a-projected-view).

The first host run disagreed with the last phase of four pairs on **both**
arms. Readback on the candidate found 350 different pixels, a peak channel
difference of 4 and no alpha difference. These are the four sample
locations reduced to projection tests. Three exercise the interpolated
mesh and the last exercises a strip directly.

| Pair | First real frame | Gap | Differing pixels | U offset in sixteenths |
|---|---:|---:|---:|---:|
| live_flick | 4 | 4 | 122 | −3502 |
| live_s085 | 4 | 4 | 10 | −1476 |
| live_s100 | 36 | 3 | 20 | −1655 |
| drift_904_0 | 0 | 2 | 198 | 14 |

Disabling contraction with the same host Clang build reproduces the
mismatches and yields −3503, −1477, −1656 and 15. The fused arithmetic
in `reference.sh` agrees with both v73 and v81 QuRT at all four offsets.
The independent scorer and host client then reproduced all 54 physical
phase checksums from the same packed endpoint bytes. The Android and
Hexagon binaries stayed unchanged. Preserve the first host logs when
checking a discrepancy. Never use the device checksums as the host oracle.

### Local motion and draw time, December 27 UTC

The v73 worker at `478ecdd8` reproduced all 234 regular CRCs and all 68
targeted phase CRCs across both arms at 720 and 1080. The two kit manifest
SHA-256 values were
`1f489384607237c3969acf501a5eb962f6ba37c0fd9347ab3c7b3ae561dd87af`
and `2d1987229bb9b042ee4e3052e344997c97d9d5273ecdeaa32eeac22a105cb1cd`.
The median change across the 16 targeted pair medians was +0.005 ms.
The two heavy 1080 turns still took 31.75 and 34.44 ms in the owner.

A diagnostic replay of the same endpoints, including 58 progressive CRCs,
measured 22.64 ms of drawing and 9.01 ms of search on the slowest ordinary
request. Median round trip was 34.63 ms. Splitting the request released
the first image at 20.05 ms and finished at 37.12 ms. Input cadence was
40 Hz, so this ×4 fixture would require 160 Hz for full display.

Two changes target the draw. `26f9620b` computes four eight-pixel groups
in a single HVX vector when both original tap trajectories are interior.
Each group still selects its own donors and confidence limits. The original
strip loop handles a clipped trajectory. Run `../check_padding.sh` with
`SIM_ARCH=v73` and `SIM_ARCH=v81` to compare 171 packed mask combinations
to the individual draws at each height. `32ece585` also caches a joint
empty-region check for projected foreground and overlay masks. The high
bits do not take part in foreground classification. The exact visibility
path handles uncertain bounds. The added `check_mesh.cpp` case checks
1.6 million strips per height with both masks and expanded overlay support.

Each optimization was tested against `478ecdd8` on identical endpoints.
For each trial, 124 ordinary and 116 progressive phase CRCs matched
the scalar replay across both arms, with no released image overwritten.
The table uses 11 warm calls per input and arm, four workers, corner 1,
a 1080p PM04 town turn and milliseconds. Each cell shows the slowest
pair median for that column. The 30 Hz case uses eight independent pairs
from a separately rendered 30 Hz stream. The ×3 case uses one 40 Hz pair.

| Worker | Input and factor | Ordinary round trip | First release | Progressive completion |
|---|---|---:|---:|---:|
| Baseline in the second trial | 40 Hz ×3 | 25.10 | 18.82 | 27.70 |
| Packed | 40 Hz ×3 | 22.04 | 17.16 | 24.55 |
| Packed with joint mask | 40 Hz ×3 | 21.29 | 16.85 | 23.80 |
| Baseline in the second trial | 30 Hz ×4 | 32.45 | 18.70 | 35.18 |
| Packed | 30 Hz ×4 | 27.51 | 17.18 | 30.34 |
| Packed with joint mask | 30 Hz ×4 | 26.05 | 17.21 | 28.95 |

The last worker also took the 40 Hz ×4 stress cases from 31.89 and 34.58
to 26.23 and 27.42 ms. Both still exceed a 25 ms input period. At a target
of 120 Hz, every measured progressive first release in the table missed
8.33 ms. The slowest observed progressive completions with both changes
were 24.23 ms for ×3 and 30.98 ms for ×4. Those leave limited room for
additional processing, handoff and presentation. These isolated requests
cannot establish app delivery, particularly with HTP sharing the cache.

| Diagnostic kit | Manifest SHA-256 |
|---|---|
| Stage breakdown | `5b52882601c0568d1c477031fd840413252a9ee8c1e6dc517dabcd8df7393ec4` |
| Packed | `21d83c89d14a5b77dc2c0d9effecfdd8a29ad8e767c068464245a70f28e43abf` |
| Packed with joint mask | `1711aaef1124a0ad545eb0e5fa4e59724df3f0dfe6a16b4ffc15d6f2e32a66a1` |

The recorded Android client additionally copied the first reply's private
stage stamps before the tail replaced them. The checked-in client uses
the existing callback and only reports the ordinary stage stamps and
first and final wall times. Neither variant changes the wire format.

### Android cache profiles on consecutive frames, December 27 UTC

The [ordinary inline client](../joint/README.md#consecutive-requests-with-the-android-inline-client)
was checked with exported Android owners and packaged v73 workers.
The two comparisons used identical source images, Android clients
and owner binaries. Each had 208 output phase checks per profile
and 1,848 timed calls in total. All output CRCs agreed with the
corresponding host build under both cache profiles. No input change
was observed. The first comparison changed all 104 candidate phase
checksums. The draw optimizations preserved all 104 in the second.

The 120 Hz cases used separate 30 Hz and 40 Hz renders of the same
town turn, PM04 endpoint reconstruction and source starts 14 through
22. The following values are the worst median time in milliseconds
across nine pairs, each measured 11 times. The middle column reports
the same foreground version measured in both comparisons. The last
column counts calls exceeding the input period out of 99 in the
second comparison. The time spans the entire `zfn_generate` call.

| Geometry and input | Cache | Original mode 70 | Foreground | Packed with joint mask | Late calls before → after draw changes |
|---|---|---:|---:|---:|---:|
| 1080, 40 Hz ×3 | Default | 26.128 | 27.136 / 27.217 | 24.208 | 72 → 0 |
| 1080, 40 Hz ×3 | Pair | 26.284 | 27.325 / 27.477 | 24.382 | 78 → 0 |
| 1080, 30 Hz ×4 | Default | 30.962 | 32.161 / 32.174 | 25.651 | 0 → 0 |
| 1080, 30 Hz ×4 | Pair | 31.183 | 32.339 / 32.343 | 25.863 | 0 → 0 |
| 720, 40 Hz ×3 | Pair | 14.934 | 15.840 / 15.828 | 13.839 | 0 → 0 |
| 720, 30 Hz ×4 | Pair | 17.759 | 18.925 / 18.878 | 16.013 | 0 → 0 |

The slowest observed 1080 ×3 calls with both draw changes took
24.671 ms under the default cache and 24.568 ms with a per-pair loan.
That leaves only 0.329 or 0.432 ms before 25 ms, with no simultaneous
game or SR work. The 1080 ×4 calls peaked at 26.126 and 26.180 ms
before the 33.33 ms period. The additional 40 Hz ×4 stress cases
exceeded their 25 ms period on all 22 calls in both 1080 profiles.
The shell checks do not establish a delivered or sustained frame rate.

* Original versus foreground kit manifest SHA-256
  `9d11d8aa82b17b8a05ba4188ff6939aa11efc2dffb94c3fc67a89086c95a011c`
* Foreground versus draw optimizations kit manifest SHA-256
  `fa156f97aac8e325f50b7135124d9ff2a2ea77c40c08f05004bfd1e639ec6aaa`
* Shared client SHA-256
  `d17ce5a163109d04cabd22516f695db77f2d71a216cdf584ec4778f35eb45432`

### Follow-up visibility and paint checks, December 27 UTC

The Android replay compared both cache placements on every arm at
720 and 1080. Every timed pair used a sequence of precomputed endpoint
images. One complete readback per phase was checked against its
corresponding host worker outside the timed calls. A changed checksum
in the table counts a phase where the two algorithms produced
different pixels. The [separate quality study](../README.md#small-two-color-moving-silhouettes)
scores those changes against known intermediate images.

| Baseline → trial | Input pairs | Phases per arm | Phases changed | Repeats | Calls, both cache modes |
|---|---:|---:|---:|---:|---:|
| Packed joint mask → local corners and projection veto | 57 | 135 | 105 | 11 | 2,508 |
| Local guards → serial silhouette | 80 | 194 | 47 | 11 | 3,520 |
| Serial → parallel silhouette | 80 | 194 | 0 | 7 | 2,240 |
| Local guards → shared overlay lookup only | 42 | 104 | 0 | 11 | 1,848 |
| Local guards → parallel silhouette with shared lookup | 80 | 194 | 47 | 7 | 2,240 |

The common 42 inputs covered the two separate source rates above,
including stress rates. The 57-pair comparison added reconstructed
forest and town motion. The 80-pair comparisons added opaque slats,
a similar blind, other layer controls, reconstructed inputs and
six pairs from recordings. The same packed client, SHA-256 starting
`d17ce5a163109d04`, was used throughout this table. Input and phase
checks passed on every arm.

The following values are worst pair median times in milliseconds,
using a cache loan per pair. Compare columns within a row. Each row
uses new measurements of both arms.

| Change | 1080 ×3, 40 Hz | 1080 ×4, 30 Hz | 1080 slats ×2, 30 Hz | 1080 slats and blind ×4, 30 Hz |
|---|---:|---:|---:|---:|
| Local guards | 24.379 → 24.302 | 25.865 → 25.790 | — | — |
| Serial silhouette | 24.308 → 24.372 | 25.717 → 25.893 | 24.355 → 31.061 | 36.936 → 44.390 |
| Parallel silhouette | 24.362 → 24.398 | 25.862 → 25.861 | 31.052 → 25.047 | 44.388 → 38.096 |
| Shared lookup | 24.322 → 24.217 | 25.790 → 25.417 | — | — |
| Combined versus local guards | 24.277 → 24.228 | 25.851 → 25.398 | 24.333 → 25.028 | 36.934 → 37.801 |

With the combined version all 21 ordinary 1080p pair medians improved
in the per-pair profile. The nine ×3 40 Hz cases peaked at 24.750 ms,
so a nominal 25 ms period leaves little room for other work. The nine
×4 30 Hz cases peaked at 25.696 ms. At 720p the corresponding worst
medians were 13.769 and 15.800 ms. The six recorded pairs were
unchanged in pixels but four 60 Hz cases took another 0.110 ms by
the median of paired differences.

Processing changed opaque artwork at 1080p still cost a median
0.687 ms extra at ×2 and 1.213 ms at ×4. Three of the ×4 pairs
missed 33.33 ms on every repeat under both workers. The large
crossing example went from 33.545 to 33.270 ms, with 2 of 7 calls
still over the period. All ×2 artwork inputs in this replay were
30 Hz. They cannot establish feasibility for 60 Hz ×2.

Two independent diagnostic runs of the earlier local guards and
one of the combined worker also matched their host CRCs. The final
diagnostic split search into twelve groups in the four unused stamp
words on a complete, unsplit request. All 480 instrumented calls
accounted for search time to within one half 20 µs quantum per
group. On the slowest 1080p blind example, repeated-call medians
were 37.805 ms overall, 19.713 ms in draw, 3.52 ms in foreground
preparation and 0.42 ms in the three silhouette scan tasks together.
The diagnostic client and owners are separate from the application
build. Neither the ordinary nor the diagnostic samples include game,
SR contention, display handoff or scanout.

| Comparison | Kit manifest SHA-256 |
|---|---|
| Local guards | `1d9b3b6d8ee9b1bc3dd1fa84eb1dab0f55c3e6856ef397637b317d3d8014897d` |
| Serial silhouette | `db2c8b3eac7049f33523036f8c5d42a6e157f76e06210081aa4b575b2b30b9bc` |
| Parallel silhouette | `af0eab80628c74993efb4f170edc86f5d00c036db513b3839fe0eccf98d313a2` |
| Shared lookup | `ea84fadd5f39d019b04b57dde301cca315c7389de373c77e44e243c5bd21c7d0` |
| Combined | `2a2007b9ac094928cd15cba3857b13803dbfe4ff524d66735e00b75c3e5bd5a0` |
| Stage breakdown | `f3f0bfa4028ed5ee140b2218fa091dabc5bc2af0380673ba9034b8b8cc412ee3` |
| Foreground breakdown | `d2ebf7ee1218f61159c3d1ce47b34e60cc5bf565b5f3fca02fd2c9e78d5e8f60` |
| Search breakdown | `694c9ddd7dc1c26a25537f218f1b9c83bdb3945aca72c97ab72067c54a2e53a1` |

## Repeated rails and tied projection votes

The v73 Android inline client checked seven repetitions in both cache
modes at both heights. The initial single-cell rail guard matched all
122 host targets, including the 18 intentional changes. The additional
reverse-playback losses in host scoring disqualified it. The final
two-cell guard and rounded-vote check matched all 103 targets and
all cut decisions, including nine changed phases at 720 and five at
1080. Its 69 input pairs produced 1,932 timed calls across both workers
and cache modes. At 1080 in paired mode the five affected pairs had
a median call-time change of +0.008 ms, with seven calls over 16.67 ms
in each arm. One of these scenes was the tinted reveal. These are
controlled app calls on rendered inputs. Timing includes generation
and the client exchange and excludes simultaneous SR and presentation.

| Comparison | Kit manifest SHA-256 | Host expectation SHA-256 |
|---|---|---|
| One cell | `c587b40c96299e026d0a37c1b9abbdf9b1fd95cfc9bffd63f879a52a2047c1ac` | `a608c25dacab785e720915f423939d8ccf0d86f51dc8b6f178dfa97efd09ad81` |
| Two cells and tied votes | `edd1fdda906e5219fb1c598f2b78cf3aa8b0a996310d9350be291cb155a79a20` | `bbee244d733d59defb873d815abb02e277409c3d6fa3f64f04a355f65614b186` |

## At 60 Hz input and ×2

This v73 run used the 82 reconstructed inputs from the mixed-scene
recipe, with seven calls per arm per input in each cache mode. It
compared the original mode 70 against `03e7f23d`. Both workers matched
the independent phase and cut expectations. Of the 82 phases, 57 had
different output. The 16.67 ms input period is an upper bound on
available time. The client returns before any presentation deadline
or contention with concurrent super-resolution can be measured.

| 1080 paired cache | Calls per arm | Calls over budget, original → trial | Worst pair median ms, original → trial |
|---|---:|---:|---:|
| Forest and town without injected layers | 126 | 0 → 0 | 16.544 → 15.260 |
| Slats and blinds | 63 | 24 → 28 | 23.815 → 22.884 |
| Tinted, faint, crossing and edited layers | 84 | 49 → 49 | 21.977 → 19.532 |
| Repeated images | 14 | 0 → 0 | 3.161 → 3.133 |

Every overrun in the paired trial came from additional layers. The
slowest blind pair spent 10.809 ms in search, 3.445 ms in planning
and 7.104 ms in drawing. One town slat median increased from 16.631 to
17.870 ms. Forest and town without inserted layers peaked at 12.584
and 15.344 ms respectively. At 720 all 287 paired calls in each arm
fit. The trial peaked at 11.482 ms. With default caching the trial
also had 77 overruns at 1080 and none at 720.

## Decoding foreground coverage once

At each 32-pixel tile, coverage, rim and guard bits are constant for
eight successive rows and all requested phases. Decode the four cells
once for each eight-row strip. The partial final tile uses only the
available strips. `check_evidence.cpp` checks both maps, all requested
phase counts and rebased destination pointers under scalar and vector
execution at both heights.

In a separate test applied to `03e7f23d`, all 194 phases and all cut
flags matched the control under both cache modes. Of the 18 ordinary
town pairs per height at 40 ×3 or 30 ×4, all 18 were faster at 1080
and 17 at 720 with paired caching. Median changes were −0.142 and
−0.055 ms. At 1080 with paired caching, the worst ×3 pair fell from
24.231 to 24.094 ms and the worst ×4 pair from 25.451 to 25.228 ms.
All 21 blind calls at 1080 ×4 still exceeded 33.33 ms. Their worst
median fell from 37.746 to 37.232 ms.

Two other optimizations also matched all 194 phases. Precomputing
radial coordinates on top of the coverage change improved the ordinary
1080 median by only 0.007 ms, with 0.016 ms extra across the full 720
mix. Broadcasting packed quarter weights through a vector permutation
in isolation slowed all 18 ordinary 1080 pairs by a median 0.086 ms.
Both were left out. Each comparison used 2,240 timed calls including
both workers, cache modes and heights. The common expectation SHA-256
for these three matches was
`dcdac86106ca1625b054b0ec0edae01845f196397fc38935d4647b1a0d5e0c5c`.

| Comparison | Kit manifest SHA-256 |
|---|---|
| 60 Hz input ×2 | `963b3796789e37e35bb593f421b89d8c336c9001e02d3de255638e34eedf0ab4` |
| Decode coverage once | `454ae27f44506578981f00f7ffd1beb794bf4da4fb829d6c8b0ae595994b0962` |
| Radial coordinates | `e6bc05babb0e1d97f0971d4931d309c198f6ab8b6ef400f1b8b793a006a8973e` |
| Packed quarter weights | `58ada1ba74325906ae594a9b4d3116245945a06cb1e656bb8568b7caea1d7b24` |

## Where the 1080p midpoint spends its time

On a physical v73 worker we replayed the 60 Hz input pack above at ×2
with seven repetitions. Of the 41 pairs per height, 18 show forest and
town without extra layers, 21 include an artificial layer and two
repeat the same frame. Each comparison used both cache placements and
both arms, giving 2,296 measured calls. The independent host and
physical worker agreed on all 82 images for each arm.

Two instrumentation builds of `03e7f23d` broke down the same calls at
20 µs resolution. Both returned all original CRCs and cut flags. For
the slowest 1080p pair with paired caching, town with a disappearing
graphic and overlapping slats at 19½, the median client call took
22.830 ms. The following times describe that pair.

| Stage | Milliseconds | Included work |
|---|---:|---|
| Input and preparation | 0.574 | Client input and initial processing |
| Search | 10.756 | 7.40 before foreground, including 2.32 for camera updates |
| Planning | 3.446 | 0.80 copy, 1.32 refine, 0.66 each for the two vote stages |
| Drawing | 7.105 | Camera, local interpolation and layers |
| Flush | 0.186 | Final worker flush |

The foreground part of search spent 0.48 ms on the initial scan, 0.70
on growth and closing, 0.40 on components, 0.22 collecting samples,
0.70 on the displacement fit and 0.86 on finishing. The top-level
numbers are separate medians. The client call also includes work
outside those worker stages. Shared camera scratch, timing stamps and
different compiled layouts make these profiles diagnostic.

At 120 Hz, one midpoint per 60 Hz source interval leaves 16.67 ms for
the entire interval. The full client call went over that period in
77/147 calls with extra layers and 0/126 ordinary calls. Reserving 1 ms for
other work would put 84 and 0 calls over the remaining time. Reserving
2 ms would put 92 and 22 over. These reserves are sensitivity checks.
The replay uses prepared inputs and does not measure simultaneous
upscaling, in-game rendering, display handoff or scanout.

Instrumentation manifest SHA-256
`05d13d5cdcac329c8396f0e02ab16a6c756860559fb3a2630d85f0cfb924d428`.
The expected host data SHA-256 was
`3a2020c4e236b8d0fcc805cb03915a2574903c93f4a4fbf519b814739205a89b`.

## Matched app comparisons after the rail and camera changes

These are physical v73 replays of the same 82 targets. The sequence,
endpoint, source, label, truth and probe hashes stayed fixed. Each
comparison used both heights, both cache modes and seven repeats of
each worker. Each completed run returned all 2,296 calls with exactly
the expected flags and pixels by CRC. A laptop storage error interrupted
the first early-exit run. Only the complete retake is included.

The first row tests decoding coverage once (`94c6ec1d`) after the
first repeated-rail change (`d9759e6a`). Two separate paths then
start from that decoded version.

* The fit step reuses interpolation weights across a component, joins
  only distinct candidate neighbors and uses direct samples inside
  checked bounds. The early exit step adds a shared edge map from the first
  camera fit, tests fixed edges before gradients and stops an invalid
  connection as soon as any intermediate cell rules it out.
* The edge and rail step adds the soft RGB and changing grating tests
  from the [foreground study](../README.md). The midpoint step then
  keeps the ordinary pixel test when the local camera samples reveal
  opposite sides of a fragment. Those two steps together are
  `3b370436`. They changed three midpoints and one midpoint
  respectively. None of the speed changes altered an image.

The last row adds both speed changes to `3b370436` in one step.
The four signed columns are the medians of 41 pairwise changes in
client time per height and cache mode, in milliseconds. Negative means
faster. The final columns use 1080 paired caching and count individual
late calls out of 287 before and after each step. Each step had its
own control run.

| Added step | 720 default | 720 paired | 1080 default | 1080 paired | Slowest 1080 paired median | Late | With 2 ms reserved |
|---|---:|---:|---:|---:|---:|---:|---:|
| Decoded cells | -0.005 | -0.014 | -0.031 | -0.007 | 22.858 → 22.733 | 77 → 77 | 116 → 113 |
| Fit weights | -0.033 | -0.029 | -0.052 | -0.040 | 22.730 → 22.561 | 77 → 77 | 110 → 111 |
| Early exits | -0.047 | -0.028 | -0.084 | -0.108 | 22.576 → 22.094 | 77 → 77 | 108 → 104 |
| Edges and rails | +0.004 | +0.005 | +0.033 | +0.036 | 22.729 → 22.758 | 78 → 78 | 111 → 115 |
| Midpoint donors | +0.010 | -0.008 | -0.035 | +0.009 | 22.622 → 22.793 | 77 → 77 | 112 → 112 |
| Combined speed changes | -0.080 | -0.071 | -0.235 | -0.289 | 22.669 → 22.208 | 77 → 77 | 114 → 100 |

A byte-identical worker served as the common endpoint of each
connected pair of trials. The median absolute difference between
these repeated controls at 1080 paired was 0.038 to 0.050 ms.
Changes near that range are difficult to distinguish from timing
variation. The combined speed changes cleared it in the matched
trial. They improved 37 of 41 pair medians, including 16 of 18
ordinary pairs and 19 of 21 pairs with added layers. The 1080
paired median search time fell by 0.283 ms. Planning and drawing
changed by less than 0.01 ms each.

The combined worker still missed 77 of 147 layered calls. No ordinary
call was late in that comparison. Reserving 2 ms for other work put
15 of 126 ordinary calls over budget with paired caching, down from
22. With default caching the corresponding figures were eight
instead of 23. At 720, all timings fit with this reserve. Reserve
sensitivity is useful for choosing a candidate. Gameplay under
contention and display timing need their own measurements.

`check_evidence.cpp` checks the faster joins, interior samples,
interpolation weights, early edge map and rejected connection paths.
The normal equations agree when the fixed-edge lookup moves earlier.
The 82 reconstructed midpoints, 3,558 eligible older targets, 630
extra and reverse targets, 864 camera and reconstruction targets and
1,104 geometric occlusions all matched the quality-only trial. The
648 stationary graphic checks matched too. Both sanitizer builds and
the two heights on both QuRT simulators passed.

| Step | Physical kit manifest SHA-256 |
|---|---|
| Decoded cells | `9eced012aff5f4cc4a637c3560620f11a9e6c4a92550e72480550b3f08979f35` |
| Fit weights | `9f144d653b23439849557c1f256150805fcc0b699c4ddecaef6ac40e981f74ef` |
| Early exits | `8aa0175f8fbacd6a422252d51dbbd0b6bc400780078e2af6aa009dbf76eb8e17` |
| Edges and rails | `35e63ad004c021973026a00c31a999ed2cd27c7b78945ae33dd688a65e4051ee` |
| Midpoint donors | `56f70ac9684b7b21144322accfad780d74717256d0763bef6bdd3ff827916bcf` |
| Combined speed changes | `aaf0cd0993d2df3f76f1cf499ee011add6d6206656c5e7e4c6ff564859e9496b` |

| Step | Expected host data SHA-256 |
|---|---|
| First three rows | `c5f7f78ec98f8a7addd5b4db3b6f5a3a5991a3eaaacde3980b8211af532bce0a` |
| Edges and rails | `6a71ce5fa5bb3cb52943be4bebbaffc9bc8702b6c4c78302f5dbc5fc5129c468` |
| Midpoint donors | `bbe413ee920f04162ef54f83dde4f4ff203f4f130bf8bb0dec70ffef62a0f302` |
| Combined speed changes | `0728d84a667639c8c384c87782a680bd4bf8365af31964455c8c73feb8795a93` |

### Camera probes and covered foreground

The next three trials each used the previous combined worker as their
control. Each run retained the same 41 endpoint pairs per resolution,
both cache layouts and seven calls per pair and arm. All 2,296 calls
in each trial matched their expected phases. The source pairs include
18 ordinary clips or adjacent pairs, 21 deliberate layered challenges
and two holds per resolution. Repeated calls measure timing variability
on those inputs. They do not add new scenes.

The first trial stops a local camera vote as soon as the observed loss
cannot beat either alternative. The bound includes all remaining
samples and removes clipped ones. The second also shares normalized
axes within one immutable fit. The third recognizes complete, stationary
foreground strips before evaluating hidden camera taps. Every eight-pixel
cell must pass the replacement test without relying on its background.
Guarded cells, shifted foreground and partial schedules keep the full
calculation. The usual foreground pass still follows fixed-panel repair.

The table reports 1080 paired-cache results at 60 source frames per
second. Changes are medians of matched pair deltas. The late set is the
same eleven pairs in all three controls.

| Trial | Median change on late pairs | Worst pair median in ms | Calls over 16.67 ms out of 287 |
|---|---:|---:|---:|
| Early vote rejection | −0.424 ms | 22.186 → 21.768 | 77 → 74 |
| Also share axes | −0.636 ms | 22.157 → 21.570 | 77 → 73 |
| Also skip covered strips | −0.934 ms | 22.306 → 21.107 | 77 → 66 |

After subtracting each trial's own control, sharing axes saved another
0.189 ms on the eleven late pairs. The complete-strip trial gained
another 0.298 ms on all nine guided foreground pairs as a group, with
every one improving. Median absolute variation between repeated control
calls aggregated by pair in that group was 0.059 ms.

For the complete-strip trial the 1080 default-cache worst median fell
from 22.010 to 20.920 ms and late calls fell from 77 to 63. Both 720
layouts improved on 37 of 41 pairs. No 720 call used the last 2 ms of
the input period. No ordinary 1080 paired-cache call exceeded the full
period, but reserving 2 ms still puts 14 of 126 over budget. The most
difficult 1080 slatted panel used 15.143 ms outside drawing alone.
Meeting that tighter budget requires further work in earlier stages.
The replay excludes display handoff and competing inference.

The last two trials reproduced the control's output checksums and state
flags for 8,936 host targets each. These include the original 3,558
eligible targets and the remaining 2,050 targets in the same study.
The 82 owner inputs, 630 additional or reversed targets, 864 camera
targets, 1,104 geometric occlusions and 648 changing graphic targets
also matched. The direct checks exercise clipped votes, changing fit
axes, every pixel lane of a covered strip and the exact replacement
thresholds. Both heights passed host sanitizers and v73 and v81
simulation.

| Trial | Physical kit manifest SHA-256 |
|---|---|
| Early vote rejection | `af96f5022fbf9e7f650d3c61de3ba39e48ef1a1a4935c2c64dbc1d49ee770cb6` |
| Also share axes | `caeccfa03031aa89697438171439d6ca07a87c3ee7b1b6e78d010a402212dd13` |
| Also skip covered strips | `aa9dd29cc73ccd703220f59b27f43c5cb9ef024650fc496a4afeb75e31a5664c` |

### Small camera turns

A further trial only changed `view.h` and `bank.h` in the worker.
When the fitted axes guarantee a small turn, two Newton steps suffice
and the denominator in the final offset rounds to one in binary32.
The solver keeps the original expression order. Wide turns, rim
requests and rays beyond the bound use the full inverse. The lattice
excludes the outer cells. Other probes explicitly check their
coordinates before using the short form.

The direct control was the complete-strip worker above. Both heights
passed sanitizers and the v73 and v81 simulators, including the
coefficient boundaries and exceptional paths. All 8,936 checksums
and state flags matched. A further 168 phases matched byte for byte
in both directions across ×2, ×3 and ×4. Their nominal camera
displacements were 0, 2, 5, 32, 64, 96 and 160 pixels. Some of these
inputs took other paths, so the tests also call the inverse directly.

The Android trial verified all 2,296 calls. As above, a late call
exceeded 16.67 ms. The reserve column allows 2 ms for other work.

| Height | Cache | Faster pairs | Median change | Worst pair median in ms | Late calls | Late with reserve |
|---|---|---:|---:|---:|---:|---:|
| 720 | Default | 33/41 | −0.071 ms | 10.044 → 9.994 | 0 → 0 | 0 → 0 |
| 720 | Paired | 33/41 | −0.052 ms | 10.240 → 10.148 | 0 → 0 | 0 → 0 |
| 1080 | Default | 35/41 | −0.067 ms | 20.986 → 20.724 | 60 → 56 | 90 → 85 |
| 1080 | Paired | 36/41 | −0.071 ms | 21.082 → 20.908 | 66 → 63 | 97 → 88 |

At 1080 with paired caching the median absolute variation of the
repeated control was 0.031 ms. The eleven previously late pairs
improved by a median 0.155 ms. All 18 ordinary pairs improved and the
reserve misses there fell from 12 to four out of 126 calls. The
largest pair regression was 0.116 ms on the forest slats at frame 18.
Its new median was 9.424 ms. Fast rotation outside the small-turn
bound can incur a branch cost. These results cover this fixed replay.

The direct kit manifest SHA-256 was
`f7250930b7f01cdcc79e6ee0ccdc37a0b190ae911495845e86da2aaa75a10c8f`.
This and the three camera trials above shared the expected output
SHA-256 `c7bdd7e0697106373a57b2d1c0c59ebb0768953a20a1801de0e43a713cd2017e`.

### Reusing camera motion at tile centers

The guided hint, proposal and midpoint pass now share the rounded
camera displacement for each tile center. A stationary seed can skip
the hint but still needs a proposal. The cache therefore covers all
centers. Hints and midpoint votes reject motion above 192 horizontal
or 64 vertical pixels. Proposal keeps its separate limits of 167 and
71. Storing the unclipped displacement preserves both tests.

The mode 70 foreground trial reuses the adjusted field between the
camera-fit and correction barriers. Each refinement writes only its
own row range. The raw vote reads the fine field, while each
correction consumes and replaces its own adjusted entry once. A
windowed job advances both frontiers monotonically. Prepared bands
only draw. A future repeat of correction, or a change to the camera
after refinement, would need a fresh sample. Connections at corners
share only normalized coefficients within their own task.

The direct small-turn control and this worker matched all 8,936 host
checksums and flags and another 168 phases byte for byte. New host,
sanitizer, v73 and v81 checks at both heights cover the clipping
limits, stationary seeds and reversed band order. Two further v73
passes matched the fine, adjusted and corner fields on 14 inputs at
both heights. They include translation, no camera, ordinary turns,
large turns, rim requests and disabled guidance.

The physical comparison matched all phases in 2,296 calls. Each row
covers 41 pairs repeated seven times per worker at ×2. The period is
16.67 ms. The reserve column leaves 2 ms for other work.

| Height | Cache | Faster pairs | Median change | Worst pair median in ms | Late calls | Late with reserve |
|---|---|---|---|---|---|---|
| 720 | Default | 35/41 | −0.058 ms | 10.063 → 10.006 | 0 → 0 | 0 → 0 |
| 720 | Paired | 24/41 | −0.035 ms | 10.187 → 10.201 | 0 → 0 | 0 → 0 |
| 1080 | Default | 28/41 | −0.040 ms | 20.721 → 20.448 | 60 → 43 | 85 → 87 |
| 1080 | Paired | 20/41 | +0.000 ms | 20.855 → 20.698 | 64 → 56 | 92 → 96 |

Planning improved for all 26 guided pairs at 720 and all 14 at 1080
in both cache modes. The paired median planning savings were 0.095
and 0.223 ms respectively. At 1080 the paired call improved on 13
of the 14 guided pairs, including all eleven previously late pairs.
The other 27 rose by a median 0.020 ms against a 0.046 ms median
absolute change when repeating the control. Ordinary pairs met the
period but missed the reserve 11 times, up from seven. Keep the
foreground change opt-in. The hard pairs still need more time than
a complete 60 Hz input interval.

The kit manifest SHA-256 was
`6da449bc737aa7f4ec650e0f8fb0be14dc77d41cc72626a225b4cf951bcaa293`.
The expected output hash is the same as for the small-turn trial.

### Silhouette growth and closure on HVX

The opt-in foreground trial can cover one row of the eighth-resolution
mask with two overlapping 128-byte vectors. Keep both loads inside the
row, borrow a neighboring byte at each vector seam and repeat only the
actual outer pixels. Each occupied seed needs two neighbors, so a sum
including its center must reach three. Exclude the overlap from the
first vector when counting. Keep the grown bits in one of the bridge
maps and the seeds in the other. Their union already contains all
grown bits. Each closure job combines both completed maps after the
bridge barrier and only writes its own rows. These changes leave the
state layout, host fallback and foreground policy intact.

The scalar reference checked the masks, counts and bridge result on
80 simulator cases across both traversal orders, heights and v73/v81
targets. For the sum of seed, growth, closure and classification, the
median isolated single-context cycle count fell from 132,339 to 36,615
at 720 and from 216,765 to 56,358 at 1080. This excludes tracing,
component labeling, transfers and scheduling. Host checks included
sanitizers at both heights, 168 direct byte comparisons on generated
turns and 3,328 fresh checks of phase CRCs and flags. A further 5,608
results carry over from the preceding trial whose host executables,
worker objects and replay scripts matched byte for byte.

These are offline checks. The 82-pair device kit uses the preceding
expected outputs. Its manifest SHA-256 is
`5fa5074eba92210285ce8450b93710768420076661843dcd0de7cf8c8a6c0c60`.
A physical comparison remains necessary for worker timing.

### Sharing the camera axes in the draw worker

The next opt-in trial normalizes one set of camera axes for each
group of five draw tiles. The same axes serve ordinary motion, a
rejected-edge proposal and the optional color veto. At the midpoint
on the quarter grid, an integral local displacement offsets each
endpoint by a multiple of one eighth of a sample. Bilinear residuals
in units of 1/64 are exact. Use an integer accumulator for the local
and stationary terms. Preserve the original fractional camera math,
including its final-row clamp. A reciprocal approximation trial did
not give consistent whole-kernel savings and is excluded.

Two implementations agreed on 16,800 projection decisions over
seven camera models, three mask conditions, 100 positions including
the borders, both evaluation orders, both heights and v73/v81.
At 1080 the median isolated simulated cycle reductions were 4.28%
on bare tiles, 6.27% with an empty mask and 2.78% with a sparse mask.
Host sanitizer and simulator checks include near-boundary rounding.
All 8,936 replay phases matched the preceding control on CRCs and
flags. Another 168 generated phases matched byte for byte.

The 82-pair kit retains the same expected outputs and has manifest
SHA-256 `be5b8d297fae2d78b70658a30a7aecabc99d7338e5a100d4bbce25426084be5b`.
These offline results leave the full physical worker timing open.

### Labeling connected runs

The next opt-in trial stores each horizontal run in the existing
label scratch row. One 16-bit word holds its half-open interval
bounds and the next its provisional label. Even an alternating row
fits. Join touching runs from the preceding row including the two
diagonals. Keep the smallest root and preserve the first increment
of a saturated label even when it already points to another root.
Only root totals survive into component filtering. Non-root counters
and parent paths need not be identical.

An independent scalar comparison checked each cell's root, root size
and seed totals, retained and component counts, final mask and compact
IDs. Both execution orders matched in host sanitizer runs on 192
generated masks per height and 57 captured from the paired owner
sequences. On v73 and v81 the same checks included ten generated
masks per height and seven and eight recorded masks at 720 and 1080.
On those recorded masks the median isolated cycle savings were 60.5%
at 720 and 56.75% at 1080 through component remapping. This measures
one part of foreground detection in simulation.

Both heights passed the focused checks. All 8,936 direct replay
phases matched the preceding control on CRCs and flags. A further
168 generated phases matched byte for byte. The device kit uses
the same 82 expected outputs and manifest SHA-256
`518b4b3f13f983462fc7c7cb262f9eb5ecb3b4543695c11a92a1e92c6be2aeb3`.
Worker timing on hardware remains unverified.

### Reusing foreground sample neighborhoods

The next opt-in trial packs the nine quarter-grid neighbors of each
selected point once on Hexagon. Every displacement under test is
within one sample of the center. Two unsigned byte dot products per
point evaluate the original bilinear weights. Round once, sum the
absolute differences and keep the existing order and strict score
comparison. A camera speed below ten or an initial error no greater
than half the point count keeps the scalar early exit. The 1,024-byte
patch is private to the fit. At both heights the v73 static stack
frame is 1,280 bytes. The instrumented fit code and its relocations
matched the packaged worker even where other routines differed on
recompilation.

Both heights passed sanitizer and v73/v81 simulator checks. For each
of six point counts from four to 64, including both sides of the
32-point boundary, an independent sum checked all 289 offsets. A
second comparison replayed 152 and 213 captured component inputs
at 720 and 1080 respectively. Scores and selected motions matched
in both orders on both simulators. Summed search cycles for those
components fell 80.62% and 84.12% on v73, 80.82% and 84.31% on v81.
Four entirely scalar 720 pairs cost nine additional cycles each.
This comparison excludes verification, retries, scheduling and the
rest of the worker.

Both controls returned the same CRCs and flags on 8,936 direct
replay phases and identical bytes on 168 additional phases. The
82 paired expectations stay fixed. Device kit manifest SHA-256
`b935466f210e4dde00c5d51c9c195bafa2af162ff9b26eefdcb1d1c097a98a3a`.
See the paired timing results below for the full call.

### Paired owner replay, December 27, 2026

Each row compares a trial with the immediately preceding build, using
the same two heights, 41 pairs per height, two cache settings, two arms
and seven repetitions. All 2,296 client calls per trial completed. All
82 expected output CRCs, decisions and preserved inputs matched in both
cache settings. Repeating a worker can change its timing. Compare arms
within a row and do not add successive deltas.

The table uses the paired cache. The call delta is the median of the
41 differences between pair medians. Drift is the median absolute
difference between the repeated control and its earlier measurement.
The two counts refer to the 287 individual 1080 calls per arm, first
against the full input period and then with 2 ms reserved.

| Trial | 720 delta / drift ms | 1080 delta / drift ms | Worst 1080 pair median ms | Over 16.67 ms | Over 14.67 ms |
|---|---:|---:|---:|---:|---:|
| Overlapping rows | −0.069 / 0.041 | −0.081 / 0.060 | 20.735 → 20.617 | 52 → 48 | 91 → 86 |
| Shared axes | −0.016 / 0.017 | +0.004 / 0.034 | 20.437 → 20.597 | 48 → 49 | 86 → 85 |
| Connected runs | −0.054 / 0.023 | −0.042 / 0.041 | 20.474 → 20.479 | 44 → 43 | 85 → 85 |
| Packed neighborhoods | −0.003 / 0.021 | −0.025 / 0.033 | 20.361 → 20.348 | 43 → 44 | 86 → 84 |

On the 27 relevant 1080 pairs, search improved by medians of 0.112,
0.070 and 0.040 ms for overlapping rows, connected runs and packed
neighborhoods respectively. The shared axes saved a median 0.028 ms
of drawing. These stage changes exceeded the corresponding repeated
control drift on 25, 23, 18 and 22 pairs. Several complete-call
differences remained within drift. With default caching the respective
1080 period misses were 48 → 42, 43 → 43, 42 → 43 and 43 → 41.

All 720 calls cleared both thresholds. In the final 1080 paired arm,
all 126 ordinary forest and town calls cleared both thresholds, with
a worst pair median of 14.392 ms. All 44 period overruns and 84
reserve overruns came from injected layers. The single largest call
increased from 20.505 to 20.596 ms despite the lower worst median.
Keep the trial opt-in. The foreground work still exceeds a complete
source interval on difficult pairs. This isolated client measures
neither competing reconstruction work nor display timing.

### Bounding the rigid translation vote

The next opt-in trial keeps the scalar brightness histograms for the
translations that can still affect a vote. It checks both directions
for 32 adjacent shifts on Hexagon, reversing the second row by whole
RGBA words. Each probe must have a uniform RGB difference within
eight levels. The total hits bound every brightness bin, and the
paired hits with equal differences bound every shared bin. If both
counts fail the scalar cutoff, that shift cannot change either the
winner or the runner. The final column keeps its scalar test. A
confirmed component below two thirds of the kept area can skip the
search entirely. A weak mask declines it and a strong mask keeps
its existing translation.

Six to eight probes, opposing shifts at both ends of the window and
alpha disagreement exercise the paired margin. Both simulators
matched the previous vote on all 49 captured search inputs and 132
constructed cases apiece. The two execution orders on 720 and 1080
showed 78.5% and 77.8% fewer summed search cycles respectively for
the 25 and 21 captured scans still needed. One stationary early exit
cost the same in aggregate and two other searches became unnecessary.
On deliberately sparse synthetic winners, the stronger bound cost
about 6,200 additional median cycles. These figures isolate one
search, excluding the fit and any time overlapping other components.

Both controls returned the same CRCs and flags on 8,936 direct
replay phases and identical bytes on 168 additional phases. The
82 paired expectations stay fixed. Device kit manifest SHA-256
`84bb4c60632cd7963d32a3855fb3142e7596bf89edbbc3fa17954b1fa3591e2a`.

### Rafter hardware comparison on 27 December 2026

At each height the same 41 owner pairs ran seven times per worker
and cache setting. All 2,296 measured calls matched the host phase
CRCs and cut decisions. The two columns at right count calls over
one 60 Hz interval, then those leaving less than 2 ms. Quantiles
use nearest rank on 287 calls in each arm. Worst median takes the
largest of the 41 pair medians. Times are in milliseconds.

| Height | Cache | p50 | p95 | p99 | Worst median | Late | Reserve |
|---:|---|---:|---:|---:|---:|---:|---:|
| 720 | default | 7.254 → 6.745 | 9.659 → 9.009 | 9.814 → 9.218 | 9.794 → 9.154 | 0 → 0 | 0 → 0 |
| 720 | paired | 7.421 → 6.892 | 9.753 → 9.228 | 10.056 → 9.382 | 9.989 → 9.294 | 0 → 0 | 0 → 0 |
| 1080 | default | 13.356 → 13.114 | 17.215 → 17.033 | 20.286 → 19.791 | 20.149 → 19.739 | 42 → 28 | 85 → 84 |
| 1080 | paired | 13.599 → 13.288 | 17.452 → 17.193 | 20.434 → 19.877 | 20.381 → 19.834 | 42 → 34 | 84 → 85 |

Paired-cache search time fell more than the repeated control drift
on all 25 active 720 scans, all 21 active 1080 scans and both 1080
bypasses. The median savings in those three groups were 0.633,
0.318 and 0.589 ms. Ordinary footage at 720 showed a higher pooled
median, 5.479 → 5.693 ms, while its p95 fell 7.949 → 7.375 ms.
The slowest individual layered call at 720 rose from 10.186 to
11.319 ms. At 1080, ordinary p95 fell 14.371 → 14.237 ms and the
maximum rose 14.529 → 14.743 ms, missing the reserve once. Layered
p95 fell 17.723 → 17.456 ms and the maximum fell 20.613 → 19.982 ms.
All remaining 1080 period misses occurred on injected layers.

An independent instrumented replay of the prior worker found that
the slowest 1080 pair spent 7.18 ms in the search before foreground
processing, including 2.60 ms on recovery and 2.08 ms on rotation
updates. Foreground processing took 2.66 ms, including 0.64 ms on
component fits. Skipping the unused rigid vote on this pair brought
measured search time from 9.921 to 9.312 ms. Its drawing and planning
still took 5.858 and 3.205 ms. Keep this experiment opt-in. The
isolated resident measures neither total game cost nor presentation.

### Keeping the foreground runs in order

This opt-in trial keeps the row runs until all component samples
have been collected. Assigning each retained run records its
interior area at the same time. The vector classifier converts
component IDs to binary occupancy, then adds the core, interior
and border masks directly. Each component carries its sampling
interval across gaps and row boundaries. The selected cells, ties
between gradients and signed speed calculations stay in raster
order, including when several labels map to one component.

A separate fixture exercises clipped and full-width runs, dropped
labels and component merges. Both Hexagon simulators replayed the
30 active 720 masks and 27 active 1080 masks in both execution
orders. They matched every mask byte, ID, area, core count, speed
and ordered anchor. The sum of simulated cycles for assignment,
classification and collection fell 72.8% at 720 and 78.2% at 1080.
On the slowest 1080 pair from the preceding comparison, assigning
the runs alone rose from 36,411 to 42,225 cycles, while the full
three steps fell from 476,958 to 141,243 cycles. These are isolated
simulation results. The physical comparison follows.

Both controls returned the same CRCs and flags on 8,936 direct
replay phases and identical bytes on 168 additional phases. Both
arms kept all 82 expected phases. Device kit manifest SHA-256
`73b3fc3104b5aebc1952dc00d192960c477d052a371c7b12228aadee4813a030`.

### Beam hardware comparison on 27 December 2026

The same 41 owner pairs at each height ran seven times per arm and
cache setting. All 2,296 calls matched the host CRCs and cut flags.
Quantiles use nearest rank over 287 calls per arm, and the worst
median uses seven calls per pair. The last columns count calls over
one 60 Hz interval and those leaving less than 2 ms. Times are in
milliseconds.

| Height | Cache | p50 | p95 | p99 | Worst median | Late | Reserve |
|---:|---|---:|---:|---:|---:|---:|---:|
| 720 | default | 6.757 → 6.677 | 9.041 → 8.916 | 9.234 → 9.214 | 9.214 → 9.067 | 0 → 0 | 0 → 0 |
| 720 | paired | 6.913 → 6.810 | 9.247 → 9.049 | 9.411 → 9.268 | 9.322 → 9.245 | 0 → 0 | 0 → 0 |
| 1080 | default | 13.168 → 12.971 | 17.049 → 16.622 | 19.797 → 19.475 | 19.781 → 19.470 | 31 → 14 | 84 → 82 |
| 1080 | paired | 13.354 → 13.133 | 17.167 → 16.863 | 19.921 → 19.716 | 19.910 → 19.712 | 36 → 23 | 84 → 85 |

In the paired cache, search time dropped more than control drift
on all 30 active 720 pairs and all 27 active 1080 pairs. Median
savings in those groups were 0.065 and 0.185 ms. The pooled 720 p90
rose from 8.521 to 8.643 ms. Ordinary and layered 720 p95 both fell,
from 7.374 to 7.332 and from 9.322 to 9.226 ms. The largest 720 call
fell from 10.661 to 9.442 ms. Ordinary and layered 1080 p95 fell
from 14.205 to 14.056 and from 17.452 to 17.285 ms.

One ordinary 1080 call reached 14.721 ms against a control maximum
of 14.638 ms, missing the reserve once. All full-interval misses
remained on injected layers. The slowest 1080 call fell from 19.998
to 19.940 ms. Treat this as an opt-in resident improvement. The
worst layered pairs still miss 60 Hz before game or display costs.

### Short turns in the guided camera path

On a weak but continuous horizontal turn, try the existing constrained
camera fit before the independent center search. The original camera
must pass the perspective classifier. Its cross-axis motion and zoom
must contribute less than a pixel together across the middle half of
the center row. Wide turns, translations, partial fits and rolls
outside these bounds keep the normal search.

Accept the proposal only when it is consistent and clears both of
the usual improvement margins. A weak, inconsistent fit becoming a
whole-frame projection still requires the independent checks. On a
miss, keep the full recovery sequence. If it returns the same weak
seed coefficients, reuse the earlier proposal.

An unrestricted trial changed 16 of 360 phases on reflected owner
textures. Restricting the travel still changed six. The perspective
test eliminated those differences but missed four more phases on
a translucent moving panel. The one-pixel guard restores those four.
On a separate set of 187 original and perturbed owner pairs, both
workers wrote identical bytes. The shortcut ran on 16 of 66 pairs
at 720 and 80 of 121 at 1080. These comparisons cover the measured
inputs. Other views can still select a different camera.

The workers matched on CRCs and flags over 8,936 direct phases
and on rendered bytes over 168 further phases. Both heights passed
the host sanitizer and the v73 and v81 simulators. The 82 fixed
owner pairs kept their expected CRCs. The kit manifest has SHA-256
`71ecf20f0ea967be85faf25ec901053552b590ef3e89f0e6fa62357a008b5ea5`.

### Spar hardware comparison on 28 December 2026

Each of the 41 pairs at each height ran seven times per arm and cache
mode. All 2,296 calls matched the host phase CRCs and cut flags.
Times are in milliseconds. The quantiles use nearest rank on the
287 calls in each group. The worst median is the highest seven-call
pair median. The last two columns count calls over a 60 Hz interval
and calls leaving less than 2 ms in that interval.

| Height | Cache | p50 | p95 | p99 | Worst median | Late | Reserve |
|---:|---|---:|---:|---:|---:|---:|---:|
| 720 | default | 6.657 → 6.670 | 8.895 → 8.673 | 9.053 → 9.005 | 9.035 → 8.953 | 0 → 0 | 0 → 0 |
| 720 | paired | 6.804 → 6.866 | 9.092 → 8.917 | 9.282 → 9.202 | 9.236 → 9.097 | 0 → 0 | 0 → 0 |
| 1080 | default | 12.938 → 11.149 | 16.764 → 16.307 | 19.619 → 16.826 | 19.585 → 16.718 | 16 → 10 | 80 → 23 |
| 1080 | paired | 13.127 → 11.365 | 16.972 → 15.868 | 19.663 → 17.006 | 19.657 → 16.913 | 24 → 10 | 84 → 32 |

With the paired cache at 1080, every one of the 22 direct hits was
faster by 1.72 ms or more. All exceeded the difference between the
two measurements of the Beam arm. Across all 41 pairs, 29 gains and
three losses exceeded that difference. The p95 for ordinary pairs
fell from 14.15 to 11.80 ms. Layered pairs fell from 17.54 to 16.88.
Seven late calls remained on the blind and three on the slats.
That is still over budget.

At 720 the shortcut helped both direct hits by at least 0.84 ms.
Across all pairs, seven gains and 18 losses exceeded the repeated-arm
difference. The pooled median and the ordinary-pair p95 ticked up.
Layered p95 fell from 9.18 to 9.07 ms. The default-cache peak rose
from 9.14 to 9.75 ms. Neither cache missed the period at 720.
The two repeated arms estimate drift on each pair. They do not
establish statistical significance.

These are isolated calls on fixed inputs. They omit the surrounding
presentation path and cannot establish displayed cadence or
gameplay quality. The shortcut remains opt-in.

### Retaining a close turn and packing visibility samples

The optional mode 70 camera path can retain its first weak estimate
when a second, constrained estimate barely misses the replacement
margin. The original must pass the short-turn and continuity checks.
The proposal must improve the ratio by more than 5% and at most 10%,
with an absolute ratio below 0.50 and a relative error below 99% of
the seed's. The seed's relative error must be below 0.67. Both fits
must remain weak. Their displacements must differ by less than two
pixels per axis on all nine probes at the center, corners and edge
midpoints. This cut one failed recovery at each height. On 187
original and perturbed inputs it cut eight additional searches over
the preceding trial, four at each height. All 187 outputs matched
byte for byte. Agreement on these probes cannot rule out a better
independent estimate on a different turn.

In the same optional worker the Hexagon path evaluates four
quarter-grid samples at once. The lane order follows the original
two-by-two cell. A full interpolation reads three source bytes on
each of three rows. Unsigned 16-bit lanes can hold the maximum
weighted sum with its rounding bias. Exact integer shifts copy the
samples directly. This also preserves raw zero-motion values on
the last row and column, where a clipped interpolation would differ.
A footprint crossing the image edge keeps the scalar loop. The two
endpoint masks keep their original bit positions and threshold.

For each height and simulator target, 1,024 synthetic cells matched
the visibility cost and mask. All 9,216 camera comparisons matched.
A separate trace replayed 14,049 real calls and 4,822 camera decisions
at the two heights on each simulator. The measured loop included the
two functions and trace unpacking. Its cost fell 17–24% across the
four active pairs. For the 1080 moving blind it fell from 2,441,514
to 1,851,765 simulated cycles. On artificial low-cost mismatches the
old camera check alone could exit sooner. These observations do not
predict wall time for the whole worker.

The direct replay kept all CRCs and flags over 8,936 phases. All
168 additional generated phases and 360 reflected owner phases
matched byte for byte. Host sanitizer checks and both Hexagon
simulators passed at both heights. The two workers reproduced all
82 fixed phases. Kit manifest SHA-256
`c9c3664fa0e5505674f11bbc33e0ebf583e86361d91c0e173c1f74bbc90e41dd`.

### Girder hardware comparison on 28 December 2026

Each of the 41 pairs at each height ran seven times per arm and cache
mode. All 2,296 calls matched the host phase CRCs and cut flags.
Times are in milliseconds. The quantiles use nearest rank on the
287 calls in each group. The worst median is the highest seven-call
pair median. The last two columns count calls over a 60 Hz interval
and calls leaving less than 2 ms in that interval.

| Height | Cache | p50 | p95 | p99 | Worst median | Late | Reserve |
|---:|---|---:|---:|---:|---:|---:|---:|
| 720 | default | 6.680 → 6.652 | 8.711 → 8.349 | 8.975 → 8.974 | 8.903 → 8.959 | 0 → 0 | 0 → 0 |
| 720 | paired | 6.857 → 6.836 | 8.997 → 8.463 | 9.257 → 9.107 | 9.165 → 9.090 | 0 → 0 | 0 → 0 |
| 1080 | default | 11.171 → 11.135 | 15.031 → 14.655 | 16.778 → 16.687 | 16.732 → 16.683 | 6 → 5 | 25 → 13 |
| 1080 | paired | 11.335 → 11.325 | 15.455 → 14.838 | 16.982 → 16.889 | 16.955 → 16.880 | 8 → 4 | 31 → 21 |

With the paired cache, retaining the close fit cut the 1080 slats
median from 16.605 to 14.259 ms. Its 720 counterpart was a different
pair, where the median fell from 8.737 to 7.049 ms. On the other
active pairs the search median beat the absolute prior-repeat
difference on 14 of 19 pairs at 1080 and 16 of 17 at 720. The whole
call exceeded that difference on the slower side on six of 41 pairs
at 1080 and three at 720. The largest such increases were 0.088
and 0.037 ms respectively. The 720 draw time also rose slightly,
by a median 0.0065 ms across the paired cases.

The 1080 layered p95 fell from 15.455 to 14.838 ms, while ordinary
p95 rose from 11.803 to 11.868 ms. The 720 default-cache worst
median rose by 0.057 ms. At 1080 all four remaining late paired
calls were on the moving blind. Its median still exceeded the
interval by 0.213 ms and the peak by 0.277 ms. Even doubling
frames under this setup leaves no room for surrounding work in
those cases. These timings cover worker calls only.

### Truss vote trial, excluded from the final combination

Each seven-by-seven vote also needs a five-by-five count. In the
optional Hexagon worker, compare each candidate column against the
thirteen columns that could appear in any of its seven overlapping
windows. Keep total matches in the low six bits and matches from
the inner five rows in the next six. Slide a five-column sum across
the counts and add the two outer columns for the large square.
Rank both windows in their original raster order. A duplicate key
has the same count and a later position, so it cannot displace its
first occurrence. The winning displacement keeps that first sample's
cost too.

All valid output windows reach at most three columns beyond either
end of the field. Both widths leave at least three empty lanes in a
64-lane vector. Those invalid lanes make a rotation safe even when
an unused partial count would wrap around. The raw and corrected
fields use the same routine. Other modes retain the preceding vote.

The scalar vote and both vector implementations agreed on 7,560 plan
comparisons at 720 and 11,340 at 1080 on each of v73 and v81. Cases
included exact ties, an isolated key in each cell, repeated columns,
range limits and the image boundaries. All 144 sampled row means at
each height and target improved. The mean reduction in simulated
cycles was 9.25% at 720 and 7.45% at 1080 on v73, and 8.96% and
7.22% on v81. Two-order repeats covered 45 of those rows. These
measurements exclude the other planning stages. The v73 1080
compiler reported an 8,192-byte local frame for the preceding
vote and 1,536 bytes each for the new caller and helper. Frame
sizes do not give a total worker stack bound.

The two simulators and host sanitizer passed at both heights.
Both freshly linked direct replay programs and their worker objects
were byte-identical to Girder at each height. They share Girder's
8,854 direct phase results. Another 82 fixed phases and 168 generated
turn phases ran again and matched. The 1080 v73 production objects
had an 8,320-byte local frame for the preceding vote and 1,536
bytes each for the new caller and helper. Kit manifest SHA-256
`b582d7e6b3c97944de47374ebf2161fceb1a0c9873214c3f9848b3ea55d8c312`.

### Truss hardware comparison on 28 December 2026

Each of the 41 pairs at each height ran seven times per arm and cache
mode. All 2,296 calls matched the host phase CRCs and cut flags.
Times are in milliseconds. The quantiles use nearest rank on the
287 calls in each group. The worst median is the highest seven-call
pair median. The last two columns count calls over a 60 Hz interval
and calls leaving less than 2 ms in that interval.

| Height | Cache | p50 | p95 | p99 | Worst median | Late | Reserve |
|---:|---|---:|---:|---:|---:|---:|---:|
| 720 | default | 6.656 → 6.654 | 8.742 → 8.361 | 9.099 → 9.014 | 8.974 → 8.956 | 0 → 0 | 0 → 0 |
| 720 | paired | 6.818 → 6.839 | 8.462 → 8.474 | 9.202 → 9.131 | 9.076 → 9.112 | 0 → 0 | 0 → 0 |
| 1080 | default | 11.146 → 11.130 | 14.679 → 14.705 | 16.754 → 16.724 | 16.733 → 16.717 | 5 → 4 | 19 → 17 |
| 1080 | paired | 11.319 → 11.317 | 14.888 → 14.885 | 16.883 → 16.829 | 16.813 → 16.825 | 7 → 7 | 25 → 28 |

The smaller local frame is the clearest gain. With the pair cache at
720, 37 of 41 plan medians improved by more than the difference
between repeated runs of the preceding worker. At 1080 only four did
and eleven rose by more than that difference. These comparisons are
sensitive to run order and do not bound measurement uncertainty.

Across whole calls the pair cache gave 4 gains and 15 losses beyond
that difference at 720, then 5 gains and 14 losses at 1080. The
largest losses were 0.143 ms and 0.169 ms. The mixed cases had a
95th percentile of 9.068 → 9.061 at 720 and 15.362 → 15.117 at
1080. The 12.400 ms peak at 720 came on the sixth repetition of
the crossing case. Its seven-call median was 9.112 ms.

The worst 1080 paired median on the blind turn rose by 0.011 ms,
and all seven calls still missed 60 Hz. The median difference across
41 pairs with the default cache was −0.007 ms at 720 and −0.015 ms
at 1080. Neither the simulator savings nor these timings establish
a general whole-call speedup. Retain this variant as a smaller-frame
experiment and as the control for the next comparisons.

### Repairing single motions at the edge of a turn

On rejected foreground proposals, a local search can settle on one
short motion where the camera travels beyond its range. The optional
worker now checks whether the camera also explains the visible colors
better. Depending on the available donors, it compares both endpoints
and the midpoint, or requires a clipped landing with one consistent
visible side. It leaves paired motions, layered plans, bracketed
choices and existing camera decisions alone. The rejected mask can
nominate a tile for inspection. It cannot veto a donor or paint color.

When both motions cross the same edge and differ by at most four
pixels per axis, the local motion sometimes explains the visible side
better. It must win at both sample pitches and at a majority of the
finer samples. In this case the translation renderer can keep the
visible donor instead of stretching the clipped color.

An abrupt switch of trajectory improved the interior while increasing
the number of large errors across tile boundaries in the captured
cases. The worker now retains half the old RGB at the edge of a newly
repaired tile, then three eighths, one quarter and one eighth. The
actual image boundary is exempt. Each generated phase keeps its own
output pointer, timing and alpha. A reference buffer holds at most
1,536 bytes of color at a time.

For this check, a severe error means at least one RGB channel missed
by 64 levels or more. Temporal error compares the change between
successive pictures with the reference change, including the two real
endpoints. The seam check compares signed color differences across
horizontal and vertical tile boundaries with the reference. Each
boundary counts once. Counts below cover the affected tiles. The
first set includes adjacent starts and reversed inputs, so the rows
and phases are not statistically independent.

| Reference stream | Changed phases | Changed tile phases | Severe pixels | Severe temporal samples | Severe seam samples | Severe internal gradients |
|---|---|---|---|---|---|---|
| Selected captured and generated cases | 19 of 1,444 | 37 | 5,070 → 545 | 7,837 → 1,304 | 232 → 105 | 734 → 541 |
| Reflected camera motion | 7 of 360 | 20 | 4,824 → 262 | 8,576 → 551 | 323 → 43 | 186 → 217 |
| Additional motion and orientations | 9 of 376 | 15 | 3,663 → 99 | 6,390 → 205 | 198 → 33 | 174 → 110 |

The last row excludes seven reused calibration phases. Every changed tile phase in these
three sets improved in total absolute RGB error. One additional
motion interval had more severe pixels. The reflected set lost 31
severe interior gradients. Individual seam losses also remain.

Holding the endpoints fixed and moving the intermediate times by up
to 4% of the interval changed the outcome. Three of the 32 perturbed
pictures and six of 44 affected tile intervals became worse in
absolute RGB. The number of severe internal gradients rose by 404
even though the total severe spatial, temporal and seam errors fell.
The inputs give the worker no evidence about which timing occurred.

Across the 8,936 direct phase checks, nine generated pictures
changed. All 30 changed tile phases improved in absolute RGB error.
They fixed 2,892 severe pixels and added 39, for a net reduction
of 2,853. None of the changed tiles had more severe pixels overall.

A [pan and roll sweep](../turns/README.md) covered 3,882 phases. It used 192
short, 128 wide and 76 earlier motion seeds at each height, with
reversals and selected changes of orientation. All 266 changed phases
improved in total absolute RGB error. All 2,002 changed tile phases
improved by the same measure. None had
more severe pixels. The overall severe count fell by 1,117,591.
These sweeps reuse inputs from development.

A second pass checked the final pixels on each changed turn after all
vetoes and fading. These 137 intervals touched 1,045 tiles across
the two heights. The next rows sum the errors over these tiles
and all their phases. A tile interval counts as a loss in a column
when that tile's error increased in the corresponding metric.
The seam count includes each boundary shared by two changed tiles
once. Temporal error includes the transitions to both endpoints.

| Metric | Absolute before | Absolute after | Tile losses | Severe before | Severe after | Tile losses |
|---|---|---|---|---|---|---|
| RGB | 323,819,370 | 103,817,139 | 0 | 1,256,973 | 139,382 | 0 |
| Time | 521,565,874 | 179,170,922 | 0 | 2,024,975 | 295,629 | 0 |
| Tile seams | 31,981,261 | 21,046,295 | 54 | 116,799 | 31,379 | 12 |
| Inside tiles | 163,036,714 | 143,207,000 | 232 | 235,344 | 185,764 | 270 |

Running the original clips in their recorded order gives a
different selection from the 8,936-phase study. The input images
overlap between these sets. Avoid adding their counts. This run
changed eight real and two fresh phases, improving all 22 affected
tile phases. It fixed 3,120 severe errors and added 76. All 918
synthetic phases kept the same errors and decisions.

The most affected fresh regression from the earlier comparisons
was on frame 29 of a captured turn at (928, 672). That tile's
increase in error against the original mode fell from 57.772 to
1.347. The worst remaining fresh tile was in frame 27 at (512, 32).
On the recorded walk, frame 14 at (192, 704) went from 28.994 worse
to 16.624 better, moving the worst regression to another tile.

The next table compares the whole proposal to the original
`806edb4c` mode 70 and a separate control with foreground disabled.
Each row uses its own reference for per-picture RGB wins and losses.
The worst column shows the largest increase in mean absolute RGB
error on one tile against that reference before and after Batten.
It can remain high even when the aggregate improves.

| Source | Reference | Phases | Wins | Losses | Severe before | Severe after | Worst tile increase |
|---|---|---|---|---|---|---|---|
| Real | Original | 1,786 | 301 | 2 | 3,565,250 | 3,231,129 | 28.994 → 24.221 |
| Real | Disabled | 1,786 | 41 | 3 | 3,237,172 | 3,231,129 | 0.389 → 0.389 |
| Fresh | Original | 590 | 332 | 150 | 6,217,915 | 5,975,418 | 57.772 → 35.915 |
| Fresh | Disabled | 590 | 246 | 6 | 6,068,198 | 5,975,418 | 8.817 → 8.817 |
| Synthetic | Original | 918 | 366 | 9 | 26,188,461 | 25,851,903 | 9.335 → 9.335 |
| Synthetic | Disabled | 918 | 214 | 144 | 26,639,110 | 25,851,903 | 105.216 → 105.216 |

Both heights passed the host sanitizer and v73 and v81 simulator
checks. The fixed host calls retained all 82 outputs and decisions. Kit manifest SHA-256
`6eae7e16c267fce7ba42e2508618879530d6c7db27224b696a77d58a3c166d4a`.

### Batten hardware comparison on 28 December 2026

Each of the 41 pairs at each height ran seven times per arm and cache
mode. All 2,296 calls matched the host phase CRCs and cut flags.
Times are in milliseconds. The quantiles use nearest rank on the
287 calls in each group. The worst median is the highest seven-call
pair median. The last two columns count calls over a 60 Hz interval
and calls leaving less than 2 ms in that interval.

| Height | Cache | p50 | p95 | p99 | Worst median | Late | Reserve |
|---:|---|---:|---:|---:|---:|---:|---:|
| 720 | default | 6.685 → 6.680 | 8.357 → 8.339 | 8.975 → 9.013 | 8.971 → 8.941 | 0 → 0 | 0 → 0 |
| 720 | paired | 6.842 → 6.883 | 8.981 → 8.921 | 9.169 → 9.224 | 9.147 → 9.169 | 0 → 0 | 0 → 0 |
| 1080 | default | 11.134 → 11.084 | 14.670 → 14.691 | 16.626 → 16.865 | 16.620 → 16.733 | 0 → 5 | 15 → 17 |
| 1080 | paired | 11.311 → 11.288 | 14.816 → 14.922 | 16.970 → 16.930 | 16.960 → 16.904 | 7 → 6 | 28 → 28 |

The fixed packet is a negative control. No phase changed. With the
pair cache, the mixed-case p95 moved from 9.118 to 9.127 ms at 720
and from 15.007 to 15.711 ms at 1080. At 720, nine of the 41 whole
call medians improved and 17 rose by more than the run-to-run
difference of the prior control. The corresponding 1080 counts were
11 and 12. The worst such losses were 0.072 and 0.137 ms. On the
1080 blind turn the paired median fell by 0.057 ms, while the default
cache rose by 0.113 ms and missed the 60 Hz interval on five calls.

A second packet with the same workers exercised eight affected pairs
and 17 changed intermediate pictures. Its kit manifest SHA-256 was
`103f6fe3c829fd2bc46b8b4bfb624aa97d6e201463bca1ab0b2e34e620c757fe`.
All 476 phase CRC checks from 224 calls matched the independent host
values in both cache modes. All eight affected medians were slower.
The following figures are for the pair cache.

| Input | Height | Factor | Median before | Median after | Largest call after |
|---|---|---|---|---|---|
| Captured turn | 720 | 3 | 15.165 | 15.323 | 15.460 |
| Recorded walk | 720 | 3 | 7.293 | 7.332 | 7.444 |
| Recorded walk | 720 | 4 | 9.465 | 9.559 | 9.825 |
| Later walk | 720 | 4 | 8.420 | 8.549 | 8.749 |
| Reflected forest | 720 | 4 | 16.913 | 17.118 | 17.338 |
| Reflected forest | 720 | 2 | 12.366 | 12.673 | 12.810 |
| Reflected town | 720 | 2 | 12.451 | 12.695 | 12.798 |
| Reflected town | 1080 | 3 | 23.988 | 24.190 | 24.322 |

The stress packet keeps 60 Hz input even at ×3 and ×4. Each arm
exceeded that period on 14 of its 56 paired calls. At 120 Hz output
the nominal source periods for ×3 and ×4 are 25 and 33.333 ms. All
calls fit those longer periods, though the 1080 ×3 case would leave
less than 2 ms on every repeat. These are arithmetic comparisons
with a different cadence. The observed cost motivates a packed
implementation of the edge blend.

### Sharing visibility and pixel reads on the Hexagon worker

The projected foreground lookup can often exclude a hidden donor in
one check of the four relevant cells. Directional quarter-cell bits
still decide whether a donor is held. A clipped footprint falls back
to the individual probes. The worker can also load each half of a
32-pixel row once when its two eight-pixel groups address the same
integer position. Fractional weights remain separate for every group
in both ordinary and masked interior strips.

On each simulator the combined lookup matched 67,584 synthetic
checks per height and 57,189 recorded queries at 720 plus 165,319 at
1080. The lookup loop used fewer cycles on all 42 active pairs, down
49.1% at 720 and 50.5% at 1080 in aggregate. These isolated loops
include the query unpacking.

The row test sampled 785 and 851 real trajectories at the two
heights over generated color patterns. It added 441 geometric cases
per height, reversed execution order and exercised both donor sides.
Every output byte matched. The sampled dispatch used about 6% fewer
cycles at both heights on v73 and v81. Some masked strips could not
share loads and cost about 0.7–0.8% more. The wider sharing rule,
allowing neighboring integer positions up to eight columns apart,
needed additional rotations. It saved little on masked strips and
was left out.

Both sanitizer runs and both v73 and v81 simulator heights passed.
The direct replay worker objects matched Batten byte for byte, and
the 82 fixed calls kept all CRCs and scene decisions. Compiler output
showed the same 3,456-byte local frame for foreground paint and
18,432, 35,072 and 51,328 bytes for the staggered renderers with
one, two and three phases. These figures describe separate functions. Kit manifest SHA-256
`ead83475be0cd70b4c3d003764558e68ff7b38c8ee70eee6941e121ba514a40d`.

### Joist hardware comparison on 28 December 2026

Each of the 41 pairs at each height ran seven times per arm and cache
mode. All 2,296 calls matched the host phase CRCs and cut flags.
Times are in milliseconds. The quantiles use nearest rank on the
287 calls in each group. The worst median is the highest seven-call
pair median. The last two columns count calls over a 60 Hz interval
and calls leaving less than 2 ms in that interval.

| Height | Cache | p50 | p95 | p99 | Worst median | Late | Reserve |
|---:|---|---:|---:|---:|---:|---:|---:|
| 720 | default | 6.660 → 6.674 | 8.328 → 8.340 | 8.999 → 8.961 | 8.957 → 8.956 | 0 → 0 | 0 → 0 |
| 720 | paired | 6.848 → 6.801 | 8.525 → 8.516 | 9.216 → 9.161 | 9.115 → 9.096 | 0 → 0 | 0 → 0 |
| 1080 | default | 11.129 → 10.990 | 14.772 → 14.587 | 16.759 → 16.430 | 16.744 → 16.422 | 5 → 0 | 18 → 11 |
| 1080 | paired | 11.284 → 11.150 | 14.857 → 14.765 | 16.877 → 16.693 | 16.868 → 16.674 | 6 → 4 | 27 → 23 |

On the mixed cases with the pair cache, p95 fell from 9.101 to
9.061 ms at 720 and from 15.059 to 14.926 ms at 1080. The 720
peak fell from 10.070 to 9.279 ms and the 1080 peak from 16.902
to 16.829 ms. Against the repeated-control differences, the paired
calls had 23 gains and three losses at 720, and 27 gains and one
loss at 1080. The largest such losses were 0.100 and 0.019 ms.
The median paired draw cost fell by 0.008 and 0.028 ms.

On the 1080 blind turn, the paired median draw fell from 5.903 to
5.655 ms. The whole-call median still missed 60 Hz by 0.007 ms.
Four paired calls remained late. All 287 default-cache calls
finished inside the bare input period in this sample. Both cache
modes still have calls short of the 2 ms reserve.

Two timing-only builds of the same worker split the 1080 blind
turn into smaller measurements. The paired medians included 1.42 ms
for the first camera fit, 1.76 for bank updates, 0.18 for other
recovery, 1.88 for foreground work and 0.80 for band copies.
The estimated paint share was 0.98 ms across four workers. That
last estimate divides aggregate worker time by four. The timings
come from separate runs and cannot be added as a single trace.

### Reusing unguarded foreground strips

A foreground cell covers eight rows. A strip without a guard, stroke
or recovered cell can decode its three acceptance thresholds once.
The Hexagon worker skips an empty strip, uses aligned endpoint
pixels for fixed motion and shares the horizontal interpolation
across neighboring rows for moving donors. Both bilinear footprints
must fit. A signed cutoff of −1 keeps empty lanes out of both the
full and half blends even when donor error is zero.

The fixed host runs contained 8,442 active strips at 720 and 20,222 at
1080. Of those, 5,781 and 15,128 respectively could use this path.
The simulator tests sampled up to 32 tiles per active pair and replayed
the recorded masks and motions over generated colors. With both call
orders on each simulator, the old and new painters agreed on all 621
sampled tiles at 720 and 640 at 1080, plus 512 synthetic tiles per
height. A separate check evaluates full and half blends on fixed and
moving donors, staggered output buffers and one to three phases.

The sampled paint loops used 36.49% fewer simulated cycles at 720 and
39.03% fewer at 1080 on v73 and v81. The 1080 sequence with the
longest prior paired calls saved 56.41% on this loop. Tiles with a
stroke on every active strip instead spent 1.91% and 1.97% more
cycles at the two heights. These figures exclude the rest of the
worker.

Host sanitizers and both simulator targets passed at both heights.
The direct replay worker objects matched Joist, and all 82 fixed
host outputs kept their CRCs and scene decisions. All three phase
counts kept the 3,456-byte local frame for the paint dispatcher.
The largest local frame in the new strip helpers was 32 bytes. Kit manifest SHA-256
`0fbcf4b9723a4e830f9f7daedb61daa5e33739c9e5445c6fec7343c2b42a3e4d`.

### Clasp hardware comparison on 28 December 2026

Each of the 41 pairs at each height ran seven times per arm and cache
mode. All 2,296 calls matched the host phase CRCs and cut flags.
Times are in milliseconds. The quantiles use nearest rank on the
287 calls in each group. The worst median is the highest seven-call
pair median. The last two columns count calls over a 60 Hz interval
and calls leaving less than 2 ms in that interval.

| Height | Cache | p50 | p95 | p99 | Worst median | Late | Reserve |
|---:|---|---:|---:|---:|---:|---:|---:|
| 720 | default | 6.663 → 6.649 | 8.769 → 8.406 | 8.961 → 8.991 | 8.949 → 8.977 | 0 → 0 | 0 → 0 |
| 720 | paired | 6.824 → 6.755 | 8.417 → 8.576 | 9.134 → 9.158 | 9.072 → 9.157 | 0 → 0 | 0 → 0 |
| 1080 | default | 11.004 → 10.880 | 14.576 → 14.416 | 16.449 → 16.137 | 16.403 → 15.976 | 0 → 0 | 10 → 9 |
| 1080 | paired | 11.158 → 11.041 | 14.733 → 14.627 | 16.665 → 16.232 | 16.648 → 16.215 | 1 → 0 | 16 → 14 |

The paired 1080 blind turn spent 5.654 → 5.193 ms in the draw
stage. Its whole-call median fell by 0.433 ms. All seven calls then
fit a 60 Hz interval. Even the longest left 0.382 ms, still less
than a 2 ms reserve. The paired mixed p95 fell from 15.168 to
15.101 ms. At 720 the paired mixed p95 rose from 9.033 to 9.076 ms
and the longest call rose by 0.038 ms. The pooled paired p95 at
720 landed on a slats case in each arm. Its median rose only from
8.390 to 8.401 ms. At the p95 rank the calls spent 0.128 and
0.271 ms respectively outside the owner. The 720 path still had
more than 7 ms left on every measured call.

Beyond the absolute difference between repeated prior measurements,
19 of 41 paired medians improved at each height. Eight rose at 720
and four at 1080, with maximum increases of 0.085 and 0.086 ms.
The default cache had a 0.427 ms improvement on the 1080 blind turn.

The serial model in `../joint/serial_cost.py` processes each
uninterrupted sequence in source order. Under the paired 1080 cache
it found no waiting in either arm at the measured rate. Adding 2 ms
to every call gave two waits in the prior and none in the candidate.
Fourteen candidate calls would still miss the shorter budget. The
median client time outside the owner was 0.131 ms. The median part
inside the owner beyond the six DSP timings was 0.564 ms. These
measurements do not identify how much was due to local memory leases.
The experiment retained the same lease and presentation boundaries.

### Combining the foreground changes

Spindle takes the Batten motion decision, Joist visibility and row
sharing, and Clasp strip painter back to Girder's consensus and
overlap code. This removes Truss from the candidate. It also changes
how the Hexagon renderer handles the four-pixel border. The reference
path keeps three RGB bytes per pixel. The Hexagon path keeps RGBA
and groups each pair of four-pixel side strips in reverse order, so
a single rotation aligns the two sides with the output row. The
interior receives zero old weight and the new alpha always passes
through. Both ways round the same integer blend.

The Hexagon buffer occupies 1,792 bytes per tile while it is being
repaired. The sampled save and blend loops used 78.26–78.44% fewer
cycles on both v73 and v81. All 18 cases at each height and phase
count improved on both targets. The integrated check uses all four
image corners, the four sides and an interior position, with one,
two and three outputs. This avoids treating an isolated loop result
as a whole-call timing claim.

The host sanitizer and both simulator targets passed at both heights.
The 82 fixed host pairs kept all checksums and cut decisions. Both
direct replay worker objects matched Batten byte for byte, so the
full direct, boundary, visibility and time-shift controls above apply
to this combination. The two archived production workers and the
test client are identical between the fixed and repair packets.

The v73 production objects kept the earlier 8,320-byte vote frame.
The largest local frame in the main project function went from
2,048 to 1,808 bytes. The new border helpers use at most 2,432 bytes
locally. The staggered renderer still has a 51,328-byte local frame
for three outputs. It completes the original tile before entering
the border helper. These figures are separate compiler frame sizes
and give no complete stack bound. Kit manifest SHA-256
`5e826f45bcd88fbb7121b5c23a13fcd4356af11eeabdb06fe88761f8822af570`.

### Spindle hardware comparison on 28 December 2026

Each of the 41 pairs at each height ran seven times per arm and cache
mode. All 2,296 calls matched the host phase CRCs and cut flags.
Times are in milliseconds. The quantiles use nearest rank on the
287 calls in each group. The worst median is the highest seven-call
pair median. The last two columns count calls over a 60 Hz interval
and calls leaving less than 2 ms in that interval.

| Height | Cache | p50 | p95 | p99 | Worst median | Late | Reserve |
|---:|---|---:|---:|---:|---:|---:|---:|
| 720 | default | 6.656 → 6.630 | 8.732 → 8.322 | 9.096 → 8.947 | 8.942 → 8.910 | 0 → 0 | 0 → 0 |
| 720 | paired | 6.823 → 6.785 | 8.953 → 8.465 | 9.202 → 9.133 | 9.193 → 9.092 | 0 → 0 | 0 → 0 |
| 1080 | default | 11.134 → 10.868 | 14.710 → 14.573 | 16.651 → 16.044 | 16.645 → 16.043 | 2 → 0 | 17 → 11 |
| 1080 | paired | 11.324 → 11.051 | 14.873 → 14.758 | 16.900 → 16.261 | 16.869 → 16.202 | 7 → 0 | 21 → 15 |

At 720 the paired mixed p95 moved from 9.121 to 9.078 ms. At
1080 it moved from 14.927 to 14.867 ms. On the latter height,
the slowest paired median fell by 0.667 ms on the blind turn.
Of this change, 0.634 ms was in draw. That pair accounted for all
seven prior 60 Hz misses. The slowest candidate call left 0.309 ms.
There were 23 gains and five losses at 720 beyond the variation
between the two Girder runs. At 1080 there were 30 gains and two
losses. The largest increases were 0.058 and 0.132 ms.

The serial replay at 1080 found no waiting in either paired arm at
the recorded cadence. All seven prior misses were the final pair
of their stream. With a 2 ms reserve, the paired case had seven
waits before and one after. The longest wait fell from 0.260 to
0.147 ms. Fifteen calls still missed the shorter budget.

The second packet kept the same 60 Hz input label across factors.
All 224 calls matched all 476 phase checks on the eight changed
intervals. The table keeps both cache modes and counts paired calls
over that recorded interval.

| Input | Height | Factor | Default median | Paired median | Paired peak | Paired late |
|---|---|---|---|---|---|---|
| Captured turn | 720 | 3 | 14.951 → 15.016 | 15.125 → 15.201 | 15.240 → 15.345 | 0 → 0 |
| Recorded walk | 720 | 3 | 7.147 → 7.173 | 7.318 → 7.345 | 7.397 → 8.176 | 0 → 0 |
| Recorded walk | 720 | 4 | 9.319 → 9.249 | 9.487 → 9.456 | 9.778 → 9.555 | 0 → 0 |
| Later walk | 720 | 4 | 8.286 → 8.253 | 8.461 → 8.467 | 8.516 → 8.551 | 0 → 0 |
| Reflected forest | 720 | 4 | 16.762 → 17.084 | 16.913 → 17.072 | 16.982 → 19.227 | 7 → 7 |
| Reflected forest | 720 | 2 | 12.210 → 12.386 | 12.290 → 12.461 | 12.340 → 13.220 | 0 → 0 |
| Reflected town | 720 | 2 | 12.260 → 12.377 | 12.445 → 12.644 | 12.690 → 12.881 | 0 → 0 |
| Reflected town | 1080 | 3 | 23.920 → 24.143 | 24.146 → 24.197 | 24.364 → 24.371 | 7 → 7 |

Repair packet manifest SHA-256
`1be4d29aef22ce1609c5e5b28676d518bae4f474c24bf46a388182f3f259448d`.

Seven of eight paired medians rose on these more expensive repairs.
The largest rise was 0.198 ms, on the reflected 720 town turn.
On the reflected forest ×4 peak, 2.062 ms elapsed outside the
owner, against 0.126 ms in the median. The DSP stages totaled
16.373 ms on the peak and 16.357 ms in the median.

Each paired arm missed the recorded 60 Hz period 14 times out of
56. Compared arithmetically with 25 ms for ×3 and 33.333 ms for ×4,
all calls would fit a 120 Hz output target. The seven 1080 ×3 calls
per cache profile would still miss a 2 ms reserve. These costs and
the remaining errors under changed event timing keep the combination
experimental.

### Preparing the first color window with incoming luma

Shuttle takes Spindle's render and moves part of the 1080 color copy
into luma reduction. It uses only memory already assigned to the
same call. On the first pair the first 520 rows of both images are
available there. On a continuation only the incoming real image is
reduced again. The preceding real still takes its color samples
from the original plane. Later windows keep the same copy or
overlap policy.

Local pyramids, retained frame history, a missing window, earlier
modes, leading output and the 720 path retain ordinary preparation.
The worker drops the prepared state on every return, including
interruption and continuation of a multi-phase job. The caller
keeps its existing memory ownership and presentation schedule.

Both heights passed the sanitizer, v73 and v81 simulator checks.
A separate byte comparison replayed 82 fixed endpoint pairs and
eight affected pairs through the full worker and three window
variants. It compared the ordinary copy with both overlap policies
using the new preparation. Each pass reversed the worker task order,
poisoned the local buffer between calls and checked the two luma
levels, scene decisions, unused output slots and every output byte.
All 62 continuations and 17 repaired pictures agreed. Each height
included two holds that bypassed the window after preparation.

The window test also checked interruption, resumed work,
nonuniform schedules and both overlap policies through mode 70.
The separate direct replay worker objects were byte-identical to
Batten at both heights. Kit manifest SHA-256
`b837a00f93d45a5718191b8212b2b837b7ff44edaf3eac9cb72ccafb4d0ff141`.

### Shuttle hardware comparison on 28 December 2026

Each of the 41 pairs at each height ran seven times per arm and cache
mode. All 2,296 calls matched the host phase CRCs and cut flags.
Times are in milliseconds. The quantiles use nearest rank on the
287 calls in each group. The worst median is the highest seven-call
pair median. The last two columns count calls over a 60 Hz interval
and calls leaving less than 2 ms in that interval.

| Height | Cache | p50 | p95 | p99 | Worst median | Late | Reserve |
|---:|---|---:|---:|---:|---:|---:|---:|
| 720 | default | 6.604 → 6.598 | 8.312 → 8.490 | 9.012 → 8.974 | 8.944 → 8.928 | 0 → 0 | 0 → 0 |
| 720 | paired | 6.786 → 6.774 | 8.835 → 8.482 | 9.081 → 9.219 | 9.074 → 9.186 | 0 → 0 | 0 → 0 |
| 1080 | default | 10.872 → 10.691 | 14.572 → 14.332 | 15.996 → 15.822 | 15.969 → 15.822 | 0 → 0 | 10 → 8 |
| 1080 | paired | 11.045 → 10.838 | 14.743 → 14.232 | 16.233 → 15.942 | 16.172 → 15.931 | 1 → 0 | 15 → 9 |

Against Spindle the median change across paired 1080 calls was
−0.189 ms. Of the 41 pair medians, 39 fell by more than the repeat
difference between the prior workers. None rose by that margin.
The default cache improved on 39 and lost on one by 0.042 ms.
The two held pairs account for the two smallest paired gains or
losses. On these holds the default medians rose by 0.021 and 0.042
ms. The paired medians changed by +0.036 and −0.020 ms.

For nine first pairs using windows, the paired medians changed by
+0.012 ms in preparation, −0.322 ms in planning and −0.296 ms for
the entire call. On the 30 continuations the corresponding changes
were −0.001, −0.175 and −0.184 ms. These are separately calculated
medians of matched differences.

On the 1080 blind turn the paired median fell from 16.172 to
15.931 ms. The mixed 1080 paired p95 fell from 15.505 to 14.715 ms.
The extra 2 ms reserve model counted 15 late calls before the change
and nine after. One dependent wait of 0.838 ms disappeared. The
largest call still left only 0.407 ms of the 60 Hz interval. The
independent serial replay agreed on all 5,040 rows, including the
eight affected pairs and both reserve settings.

At 720 the new copy never ran. The candidate object still had three
functions of different sizes. With the pair cache seven medians
improved and 15 rose beyond repeat noise. The median change was
+0.012 ms and the worst loss was 0.112 ms. The mixed paired p95
rose from 9.033 to 9.067 ms.

On the second packet all 224 calls retained the 476 expected
intermediate checksums. The 1080 town median improved by 0.318 ms
in the paired profile, while its peak rose by 0.204 ms. As before,
the 720 forest ×4 and 1080 town ×3 exceeded the 60 Hz input period
every time. The packet still uses 60 Hz for all factors.

| Input | Height | Factor | Default median | Paired median | Paired peak | Paired late |
|---|---|---|---|---|---|---|
| Captured turn | 720 | 3 | 15.051 → 15.110 | 15.222 → 15.322 | 15.323 → 16.105 | 0 → 0 |
| Recorded walk | 720 | 3 | 7.105 → 7.144 | 7.296 → 7.310 | 8.234 → 7.445 | 0 → 0 |
| Recorded walk | 720 | 4 | 9.262 → 9.287 | 9.430 → 9.429 | 9.455 → 9.558 | 0 → 0 |
| Later walk | 720 | 4 | 8.268 → 8.234 | 8.471 → 8.452 | 8.661 → 8.524 | 0 → 0 |
| Reflected forest | 720 | 4 | 16.902 → 17.018 | 17.147 → 17.101 | 17.655 → 17.513 | 7 → 7 |
| Reflected forest | 720 | 2 | 12.329 → 12.285 | 12.445 → 12.511 | 12.641 → 12.872 | 0 → 0 |
| Reflected town | 720 | 2 | 12.439 → 12.430 | 12.593 → 12.535 | 12.669 → 12.935 | 0 → 0 |
| Reflected town | 1080 | 3 | 24.095 → 23.800 | 24.126 → 23.808 | 24.401 → 24.604 | 7 → 7 |

Repair packet manifest SHA-256
`7a9d43cf96300003a371f021576cb444279bac1d595e0037735270a8a3026e37`.

### Crown stress comparison on 28 December 2026

Compare Girder with Shuttle on the [twelve frozen turns](../turns/README.md).
These inputs come from the synthetic short and wide series. At each
height and factor the lower median and largest changes in pixel
coverage were selected before measurement. This deliberate selection
can expose difficult calls. It cannot estimate their frequency.

Run the turns at nominal input rates of 60 Hz ×2, 40 Hz ×3 and
30 Hz ×4. Each rate corresponds to 120 output slots per second.
The largest ×3 and ×4 intervals at both heights each have one extra
interval that repeats the last real picture. Preserve history on
these four holds. In a serial replay each hold also inherits any
cost left over from the turn. Reset between independent turns.

Both cache profiles used seven repetitions of each input per arm.
All 448 calls and 952 intermediate checksums matched the expected
values. The two arms differed on all 24 generated turn pictures and
agreed on all ten generated hold pictures. No interval cut. The
client ran without pacing or presentation. Compare call times only
with the input periods and the separate model reserving 2 ms.

Times are milliseconds. Every arrow compares Girder with Shuttle.
Late counts are out of seven paired calls in the row. The final
column counts paired calls with less than 2 ms left.

| Height | Factor | Seed | Default median | Paired median | Paired peak | Late | Reserve |
|---|---|---|---|---|---|---|---|
| 720 | ×2 | 4 | 13.748 → 13.919 | 13.927 → 14.077 | 14.069 → 14.305 | 0 → 0 | 0 → 0 |
| 720 | ×2 | 75 | 16.313 → 16.409 | 16.512 → 16.612 | 16.612 → 16.995 | 0 → 2 | 7 → 7 |
| 720 | ×3 | 99 | 15.979 → 15.995 | 16.187 → 16.165 | 16.496 → 16.394 | 0 → 0 | 0 → 0 |
| 720 | ×3 | 177 | 15.727 → 15.706 | 15.798 → 15.862 | 15.929 → 15.901 | 0 → 0 | 0 → 0 |
| 720 | ×3 | 177 hold | 1.336 → 1.310 | 1.511 → 1.487 | 1.589 → 1.697 | 0 → 0 | 0 → 0 |
| 720 | ×4 | 135 | 15.816 → 15.867 | 15.882 → 15.951 | 16.275 → 16.353 | 0 → 0 | 0 → 0 |
| 720 | ×4 | 108 | 17.935 → 18.050 | 18.075 → 18.167 | 18.355 → 18.263 | 0 → 0 | 0 → 0 |
| 720 | ×4 | 108 hold | 1.632 → 1.501 | 1.633 → 1.660 | 1.888 → 1.691 | 0 → 0 | 0 → 0 |
| 1080 | ×2 | 160 | 22.891 → 22.823 | 23.184 → 23.260 | 23.397 → 23.396 | 7 → 7 | 7 → 7 |
| 1080 | ×2 | 3 | 20.576 → 20.591 | 20.855 → 20.740 | 21.676 → 20.796 | 7 → 7 | 7 → 7 |
| 1080 | ×3 | 105 | 28.484 → 28.705 | 28.771 → 28.962 | 28.820 → 29.015 | 7 → 7 | 7 → 7 |
| 1080 | ×3 | 15 | 25.109 → 25.279 | 25.284 → 25.531 | 25.364 → 26.138 | 7 → 7 | 7 → 7 |
| 1080 | ×3 | 15 hold | 3.150 → 3.180 | 3.408 → 3.342 | 3.674 → 3.543 | 0 → 0 | 0 → 0 |
| 1080 | ×4 | 153 | 30.064 → 30.109 | 30.327 → 30.307 | 30.882 → 30.408 | 0 → 0 | 0 → 0 |
| 1080 | ×4 | 63 | 26.591 → 26.798 | 26.662 → 27.075 | 26.810 → 27.862 | 0 → 0 | 0 → 0 |
| 1080 | ×4 | 63 hold | 3.742 → 3.695 | 3.856 → 3.884 | 3.929 → 3.999 | 0 → 0 | 0 → 0 |

The paired profile missed 28 → 30 of 84 turn calls and the default
profile missed 27 → 29. With a 2 ms reserve both profiles missed 35
in both arms. Every paired 1080 ×2 and ×3 turn missed on both
versions. The only default 1080 difference was one additional ×3
miss on seed 15. No ×4 turn missed. No hold missed either model.
The largest modeled wait for a paired hold grew from 0.364 to
1.138 ms. Even with the additional 2 ms cost on both calls every
hold kept at least 16.56 ms of headroom. All 896 modeled records
matched a separate serial replay.

The 720 turn at seed 75 added two paired misses and one default
miss. Its paired search median was 11.201 ms. At 1080 the ×2 turn
at seed 160 spent 9.332 ms in search and 8.461 ms drawing. The ×3
turn at seed 105 spent 10.207 ms in search and 13.160 ms drawing.
These are separate stage medians. The fixed 41-pair runs alone
do not establish enough margin on high-coverage turns.

Crown kit SHA-256
`2fd951fe28bb43a3963fe18dafc9539ba2e78990895f10b67297d4cd93ff2614`.

### Short-turn camera fit on 28 December 2026

In mode 70 or later the Hexagon worker can specialize a quarter-scale
dense fit once it has a fixed-edge stencil. Use the original sample
order and the original floating-point operations. In iterations 10
through 21 the final grid spacing and robust weights are fixed and
no early rejection totals remain to be accumulated. Recheck the
current camera at each iteration. A ring fit, a large turn, a lens
parameter above two or a missing stencil takes the ordinary path.

Both projected taps are strictly inside the grid after the original
bounds check. Each tap therefore rounds to the nearest nonnegative
coordinate by adding one half and truncating. The rounded stencil
lookup still needs its outer-cell check. No sampling, filtering or
drawing thresholds change.

The host, v73 and v81 tests compared every byte of all four matrix
fragments to both the old update and the fallback on the same target.
Floating-point sums can differ between compilers. At each height,
eight cameras, both source orders and three iterations gave 48 cases.
The new update took fewer simulated cycles in every case. The totals
fell by 23.08% at 720 and 22.55% at 1080 on each simulator. These
percentages cover only the matrix update.

For the 41 original pairs at each height a host replay checked the
matrix before every solve. At 720 the specialization applied to 107
of 137 updates in 22 pairs. At 1080 it applied to 118 of 128 updates
in 24 pairs. It covered every update of the blind turn at index 23,
six at 720 and twelve at 1080. The eight affected pairs and twelve
frozen camera turns had no eligible updates.

Keep those 41 calls per height at 60 Hz separate from the two extra
runs of the blind turn at 40 Hz ×3 and 30 Hz ×4. Each extra run starts
a new sequence and follows its two real endpoints with the second
endpoint again. These four additional calls per height exercise the
longer draw and subsequent hold. They add no independent footage.
Only the generated output checksums and measured worker times are
available. No scanout or frame pacing was measured.

The same instrumented comparison also replayed all frozen source
pairs against the retained per-phase flags, absolute and squared
RGB errors and severe counts. Every result matched.

| Set | Pairs | Phases | Eligible pairs | Eligible updates | All updates |
|---|---|---|---|---|---|
| Real | 1016 | 1,786 | 0 | 0 | 1,025 |
| Fresh | 336 | 590 | 18 | 80 | 3,546 |
| Synthetic | 523 | 918 | 61 | 304 | 2,213 |

### Rung hardware comparison on 28 December 2026

All 2,520 calls and 2,856 phase checks matched. Both cache profiles
used seven repetitions per arm. The 41 original pairs at each
height supply 287 calls per arm and profile. Use nearest rank for
the upper quantiles. The mixed p95 excludes clean and held pairs.
The final two columns count calls over the period, then calls
leaving less than 2 ms in the period. Every arrow compares Shuttle
with Rung. Times are in milliseconds.

| Height | Cache | p50 | p95 | p99 | Peak | Mixed p95 | Late | Reserve |
|---|---|---|---|---|---|---|---|---|
| 720 | default | 6.649 → 6.550 | 8.489 → 8.423 | 9.018 → 9.177 | 11.093 → 9.906 | 8.956 → 8.968 | 0 → 0 | 0 → 0 |
| 720 | paired | 6.821 → 6.712 | 8.527 → 8.969 | 9.151 → 9.263 | 9.203 → 9.447 | 9.093 → 9.159 | 0 → 0 | 0 → 0 |
| 1080 | default | 10.773 → 10.637 | 14.041 → 14.423 | 15.997 → 15.533 | 16.160 → 17.301 | 14.853 → 14.783 | 0 → 1 | 8 → 8 |
| 1080 | paired | 10.924 → 10.828 | 14.311 → 14.345 | 16.126 → 15.707 | 16.287 → 15.831 | 14.836 → 14.959 | 0 → 0 | 12 → 10 |

With the paired cache, medians fell by more than the measured
difference between repeats of the preceding worker on 21 of 22
eligible pairs at 720 and 21 of 24 at 1080. None rose by that
margin at 720 and one did at 1080, by 0.032 ms. The median changes
on the eligible pairs were −0.158 and −0.140 ms. The 720 paired
p95 rose by 0.442 ms. Its largest pair-median increase was 0.111 ms
on index 30, which used the fallback. The 1080 paired mixed p95
rose by 0.123 ms.

For the 1080 blind turn the paired median fell from 16.091 to
15.705 ms and search fell from 6.348 to 5.911 ms. The paired peak
fell from 16.287 to 15.831 ms. All seven repetitions still left
less than 2 ms in the period. The default median fell from 15.915
to 15.524 ms, but one default call took 17.301 ms. Search took
5.966 ms on that call. The difference between the whole call and
the owner measurement was 1.968 ms. Keep that miss in the result.

The following rows cover only the additional calls. No call missed
the period or consumed the 2 ms reserve. No hold waited in either
model. A separate serial replay agreed on all 5,040 records.

| Height | Factor | Input | Default median | Paired median | Paired peak |
|---|---|---|---|---|---|
| 720 | ×3 | Turn | 9.380 → 9.261 | 9.597 → 9.399 | 9.858 → 9.834 |
| 720 | ×3 | Hold | 1.302 → 1.279 | 1.448 → 1.464 | 1.478 → 1.651 |
| 720 | ×4 | Turn | 11.277 → 11.166 | 11.494 → 11.364 | 11.547 → 11.643 |
| 720 | ×4 | Hold | 1.491 → 1.493 | 1.713 → 1.660 | 1.828 → 1.779 |
| 1080 | ×3 | Turn | 21.395 → 21.037 | 21.539 → 21.193 | 22.399 → 21.286 |
| 1080 | ×3 | Hold | 3.139 → 3.243 | 3.339 → 3.370 | 3.403 → 4.111 |
| 1080 | ×4 | Turn | 25.966 → 25.567 | 26.139 → 25.728 | 26.452 → 25.779 |
| 1080 | ×4 | Hold | 3.677 → 3.696 | 4.001 → 3.849 | 4.043 → 3.891 |

The control kept the tested Shuttle binaries at both heights.
Three attempts to recover the earlier 720 binary while keeping the
new 1080 binary changed both DSP objects. Guarding the flag reset,
removing the field and conditionally excluding the full prefix all
failed the byte comparison. None entered this test.

Rung kit SHA-256
`8d70e4dc44a02d6547b1168e16688421071ba4bb5ef8a3eb86eb5ce87ec59a3e`.

### Advancing the retained color window on 28 December 2026

Reel combines two tasks in mode 70 or later at 1080. Each worker
owns a chain of eight-row groups in one color plane. Rows with the same remainder modulo the step go to the
same task. Walk from top to bottom, copying each group before a later
write can cover it, then fill the incoming group. The first window
and the fallback keep their existing loads. This removes one barrier
per retained advance. No rows are assumed to survive another RPC.

The host compared 136 advances at steps from 160 to 448 rows, including
bottom replication, wide schedules and reordered tasks. On v73 and
v81 each of eight simulator cases matched the previous window bytes.
Both reduced the total cycles for the isolated move and fill by 11.36%.
The full host comparison poisoned each window on entry, reversed task
order at each barrier and checked four policies against 153 reference
pictures. Both retained policies executed 131 fused advances at 1080.
The other policies and all 720 runs executed none.

The compiler guard excludes the new operation at 720. The rebuilt
720 DSP object still differs, including code outside the modified
path. Keep its measurements as a negative control. Both Android owners
matched the prior builds byte for byte.

The two offscreen kits compared all 2,968 timed calls and 3,808 output
checks across both arms and profiles. Every checksum matched. Separate
serial calculations agreed on 5,936 records. These times exclude the
app and display. Each arrow compares Rung with Reel in milliseconds,
with seven repetitions. Late and reserve count calls missing their own
period and calls leaving less than 2 ms, respectively. The first table
uses the same 287 original calls per arm, height and profile as above.

| Height | Cache | p50 | p95 | p99 | Peak | Mixed p95 | Late | Reserve |
|---|---|---|---|---|---|---|---|---|
| 720 | default | 6.540 → 6.526 | 8.318 → 8.553 | 9.092 → 8.985 | 9.962 → 9.257 | 8.941 → 8.924 | 0 → 0 | 0 → 0 |
| 720 | paired | 6.716 → 6.717 | 8.994 → 8.596 | 9.338 → 9.207 | 13.011 → 9.353 | 9.127 → 9.071 | 0 → 0 | 0 → 0 |
| 1080 | default | 10.649 → 10.627 | 14.328 → 14.251 | 15.515 → 15.451 | 15.761 → 16.289 | 14.618 → 14.589 | 0 → 0 | 7 → 7 |
| 1080 | paired | 10.818 → 10.773 | 14.330 → 14.200 | 15.702 → 15.640 | 15.815 → 15.695 | 14.739 → 14.842 | 0 → 0 | 14 → 9 |

At 1080, 31 of the 41 paired-cache medians fell by more than the
difference between Rung repeats and two rose by that margin. The median
pairwise call change was −0.093 ms and the planning change was −0.068 ms.
The planning measurement includes both color moves. The 1080 mixed p95
rose by 0.103 ms. The default peak included 0.982 ms outside the owner.
The 720 paired medians split evenly with 13 larger gains and 13 larger
losses. Their median change was −0.004 ms.

At 1080 the blind turn's paired median at 60 Hz ×2 fell from 15.698
to 15.593 ms and its peak from 15.815 to 15.695 ms. All seven still
consumed the 2 ms reserve. The extra 40 Hz ×3 and 30 Hz ×4 medians
fell from 21.229 to 21.027 and 25.840 to 25.760 ms, respectively.
Neither extra turn nor its hold consumed the reserve at either height.

The next table uses Crown's six demanding turns per height, each at
its own cadence, for 42 calls per arm and profile. Both arms now include
the same foreground repairs. Read the timings alongside the counts,
since the longest calls had the longest periods.

| Height | Cache | p50 | p95 | p99 | Peak | Late | Reserve |
|---|---|---|---|---|---|---|---|
| 720 | default | 16.023 → 16.052 | 18.075 → 18.132 | 18.107 → 18.910 | 18.107 → 18.910 | 0 → 1 | 7 → 8 |
| 720 | paired | 16.201 → 16.243 | 18.258 → 18.375 | 18.579 → 19.196 | 18.579 → 19.196 | 3 → 3 | 8 → 7 |
| 1080 | default | 26.081 → 26.187 | 30.210 → 30.016 | 30.263 → 30.323 | 30.263 → 30.323 | 28 → 27 | 28 → 28 |
| 1080 | paired | 26.243 → 26.218 | 30.978 → 30.416 | 31.215 → 30.662 | 31.215 → 30.662 | 28 → 28 | 28 → 28 |

All six 1080 paired turn medians fell. The median change was −0.089 ms,
including −0.043 ms in planning. The two ×2 turns and both ×3 turns
still missed every paired deadline. The worst paired overrun rose
from 6.680 to 7.014 ms. On those two calls owner time fell from 23.074
to 22.661 ms and time outside the owner rose from 0.273 to 1.019 ms.
At 720 one extra default ×2 call missed by 0.075 ms. That call took
16.742 ms with 0.153 ms outside the owner. One fewer default ×3 call
missed at 1080.

No hold missed a deadline. Seven of 14 paired holds at 1080 waited in
both serial models. The largest paired hold took 7.018 ms, including
3.263 ms outside the owner. These selected turns still lack the margin
to support a real-time claim.

Kit SHA-256

- reel1 `ea3a81fb0590cc477b380f08839a57bcce694bb39e091cee55f30a22dcce7141`
- reelroll1 `6f7fcb67b4444ae2e95f550b28c9d2335a6186fd9f01625e2b897f3edd3abaee`

### Solving bounded camera turns on 28 December 2026

Tangent specializes the robust camera fit on the DSP in mode 70 or
later. It needs the fixed-pixel stencil, nonnegative calibrated curvature
at most 145, normalized radial terms with a combined magnitude at most
0.5, and normalized roll no larger than 0.125 in magnitude. This range
keeps the denominator clear of zero for both Newton steps. It preserves
the existing small-turn shortcut, sample order, clipping, weights and
solver. Larger turns still use the general path.

All 192 isolated fits per target matched the earlier equation bytes on
both v73 and v81. Cycles fell for every fit. Totals fell 16.27% at 720
and 16.62% at 1080. These are isolated solver measurements.

The host reran both computations and checked identical equation bytes
within every update, including 575 specialized updates on 33 recorded
pairs, 3,129 on 202 fresh pairs and 1,484 on 88 synthetic pairs. The
flags, absolute and squared RGB errors and severe counts matched across
all 3,294 phases. A separate 153-picture replay matched every previous
checksum. Tangent took 227 of 264 updates at 720 and 212 of 227 at 1080
in the demanding turn set. It took 19 of 149 and 7 of 152 in the fixed
set. The blind turn at index 23 still used the small-turn path.

The paired offscreen runs compared Reel with Tangent. All 3,808
output checks matched across 2,968 calls, and both serial models agreed
on all 5,936 timing records with zero or 2 ms reserved for other work.
Times are milliseconds per call. The app and display are outside the
measurement. Late counts misses at the actual cadence. Reserve counts
calls that leave less than 2 ms.

For the original 41 pairs at 60 Hz ×2 each row covers 287 calls per arm.
Mixed p95 uses 147 calls after excluding the clean and held controls.

| Height | Cache | p50 | p95 | p99 | Peak | Mixed p95 | Late | Reserve |
|---|---|---|---|---|---|---|---|---|
| 720 | default | 6.554 → 6.508 | 8.843 → 8.393 | 9.095 → 8.998 | 10.374 → 9.044 | 8.969 → 8.932 | 0 → 0 | 0 → 0 |
| 720 | paired | 6.717 → 6.692 | 8.469 → 8.510 | 9.188 → 9.181 | 9.451 → 9.436 | 9.084 → 9.081 | 0 → 0 | 0 → 0 |
| 1080 | default | 10.598 → 10.592 | 14.336 → 14.373 | 15.563 → 15.428 | 15.621 → 15.468 | 14.568 → 14.628 | 0 → 0 | 7 → 7 |
| 1080 | paired | 10.796 → 10.785 | 14.558 → 14.396 | 15.601 → 15.673 | 15.636 → 15.887 | 14.842 → 14.757 | 0 → 0 | 10 → 8 |

The 1080 paired medians changed little overall. Six gains and 17 losses
exceeded the difference between repeated Reel runs on the same pair.
The median pairwise change was +0.005 ms. At index 23 the median rose
from 15.565 to 15.641 ms. Of the 0.251 ms peak increase, 0.249 ms was
outside the worker owner. The extra 40 Hz ×3 and 30 Hz ×4 medians
changed from 21.237 to 21.213 and 25.624 to 25.820 ms respectively.
Neither those calls nor their holds missed the 2 ms reserve.

For the six demanding turns each row covers 42 calls per arm, with
two turns at each cadence. The longest calls have the longest periods.

| Height | Cache | p50 | p95 | Peak | Late | Reserve |
|---|---|---|---|---|---|---|
| 720 | default | 16.049 → 15.681 | 18.065 → 17.934 | 18.347 → 17.974 | 0 → 0 | 7 → 7 |
| 720 | paired | 16.189 → 15.924 | 18.255 → 18.097 | 18.525 → 18.164 | 3 → 0 | 7 → 7 |
| 1080 | default | 26.011 → 25.833 | 30.117 → 29.839 | 30.172 → 29.874 | 28 → 24 | 28 → 28 |
| 1080 | paired | 26.550 → 25.965 | 30.244 → 30.049 | 30.341 → 30.369 | 28 → 27 | 28 → 28 |

Every turn median fell by more than the difference between Reel
repeats at each height and cache setting. At 1080 the paired median
change was −0.244 ms per turn, including −0.269 ms in search.
The two ×2 medians went from 23.127 to 22.768 and 20.652 to 20.414 ms.
The ×3 medians went from 28.920 to 28.560 and 25.438 to 25.189 ms.
The ×4 medians went from 30.234 to 30.025 and 26.936 to 26.909 ms.

Keep Tangent on the opt-in route. All 14 paired ×2 and 13 of 14 ×3
calls at 1080 still missed. The largest paired overrun fell from 6.858
to 6.235 ms. The default one rose from 6.358 to 6.643 ms, including
an increase from 0.207 to 1.086 ms outside the owner. The smallest
paired margin at 720 was 0.159 ms. No hold missed its period. At
1080 the modeled number of holds waiting behind an earlier turn fell
from seven to six with paired cache and from seven to three by default.

Kit SHA-256

- tangent1 `622beb1fdd8b97bc0c5c65fe7bcbd5c6f2830b066c21ec0bc25da9def46661c1`
- tangentroll1 `fc14c14fb154d179b475c8cd2fe357fa4199aa09abdd9592dc90154000468bbf`

### Sampling a single visible donor on 28 December 2026

Keel shortens the paired 16-pixel strip path on the DSP in mode 70
or later. When both halves entirely miss the same source, and both
32-pixel reads from the other source fit, only the visible source is
resampled. The halves retain their independent positions and fractional
weights. Their stationary checks still run against the unmodified inputs.
A partial edge, crossed donors or any mask risk keeps the previous path.
Window selection still accounts for both sources.

Host replay logged positions after all visibility checks, with every
checksum equal to its frozen packet. In Crown's six turns at 1080,
12,624 of 15,244 unmasked narrow strips on an edge had one visible
source. At 720 the count was 7,022 of 8,481. The 45-pair set offered
only 47 such strips at 1080 and two at 720.

A separate target test drew 128 sampled narrow strips per active turn,
then 128 each for left-only, right-only, partial edges and interiors.
All 1,280 strips per height matched the previous output on v73 and v81,
and the combined checksums matched the scalar host. Running the six
groups of sampled strips in both orders reduced isolated cycles 31.73%
at 720 and 26.69% at 1080. The one-source groups saved 60.99% and
61.35%. Partial edges cost 1.18% and 1.12% more, and interiors cost
0.44% and 0.32% more. These figures cover the sampled strip dispatcher,
excluding mask lookup and all work outside the strip.

The paired offscreen runs compared Tangent with Keel. All 3,808
output checks matched across 2,968 calls, and both serial models agreed
on all 5,936 timing records with zero or 2 ms reserved for other work.
Times are milliseconds per call. The app and display are outside the
measurement. Late counts misses at the actual cadence. Reserve counts
calls that leave less than 2 ms.

For the original 41 pairs at 60 Hz ×2 each row covers 287 calls per arm.
Mixed p95 uses 147 calls after excluding the clean and held controls.

| Height | Cache | p50 | p95 | p99 | Peak | Mixed p95 | Late | Reserve |
|---|---|---|---|---|---|---|---|---|
| 720 | default | 6.535 → 6.550 | 8.784 → 8.367 | 9.044 → 9.054 | 9.868 → 9.224 | 8.934 → 8.926 | 0 → 0 | 0 → 0 |
| 720 | paired | 6.707 → 6.695 | 8.950 → 8.980 | 9.184 → 9.192 | 9.990 → 9.325 | 9.078 → 9.051 | 0 → 0 | 0 → 0 |
| 1080 | default | 10.604 → 10.607 | 14.128 → 13.948 | 15.444 → 15.424 | 15.489 → 15.579 | 14.740 → 14.749 | 0 → 0 | 8 → 8 |
| 1080 | paired | 10.785 → 10.799 | 14.498 → 14.106 | 15.609 → 15.712 | 15.675 → 15.860 | 14.889 → 15.066 | 0 → 0 | 11 → 10 |

At 1080 with paired cache, five medians fell and 20 rose by more than
the difference between Tangent repeats. The median pairwise change
was +0.030 ms. The mixed p95 rose 0.177 ms while the overall p95
fell 0.392 ms. The median for index 23, with just three eligible
strips, rose from 15.574 to 15.656 ms. Its peak rose from 15.675
to 15.860 ms, including 0.101 ms more time outside the worker owner.
The additional ×3 and ×4 medians rose from 21.102 to 21.176 and
25.807 to 25.971 ms. Neither missed its reserve.

For the six demanding turns each row covers 42 calls per arm, with
two turns at each cadence. The longest calls have the longest periods.

| Height | Cache | p50 | p95 | Peak | Late | Reserve |
|---|---|---|---|---|---|---|
| 720 | default | 15.653 → 15.398 | 17.924 → 16.504 | 18.112 → 16.586 | 0 → 0 | 7 → 7 |
| 720 | paired | 15.853 → 15.443 | 18.035 → 16.690 | 18.103 → 17.954 | 0 → 0 | 7 → 7 |
| 1080 | default | 25.878 → 24.876 | 29.858 → 28.041 | 30.004 → 28.646 | 24 → 21 | 28 → 28 |
| 1080 | paired | 26.011 → 24.803 | 29.944 → 28.175 | 30.198 → 28.279 | 28 → 21 | 28 → 28 |

All twelve paired-cache turn medians fell by more than the difference
between Tangent repeats. At 720 the median change was −0.791 ms.
The tightest paired margin rose from 0.100 to 0.402 ms. At 1080 the
median change was −1.293 ms per turn, including −1.245 ms in drawing.
The two ×2 medians went from 22.784 to 21.772 and 20.410 to 20.165 ms.
The ×3 medians went from 28.559 to 26.496 and 25.231 to 23.997 ms.
The ×4 medians went from 29.866 to 28.131 and 26.816 to 25.463 ms.

Keep Keel on the opt-in route for the turn gains. At 1080 the second
×3 turn reached all seven deadlines in both profiles, though none had
2 ms to spare. Both ×2 turns and the first ×3 turn still missed every
deadline. The largest paired overrun fell from 6.384 to 5.212 ms.
No hold missed its period. At 1080 the modeled number of holds waiting
behind an earlier turn fell from seven to zero with paired cache and
from three to zero by default.

Kit SHA-256

- keel1 `fa82aa53a36aabc76c8a8fec794f924bf7cd86240f528a79df9eac831b8ea688`
- keelroll1 `35732ead62ad953571aa0b5336e17342b8e2d93fb6c5de6f098382bf0b4d5b99`

### Avoiding repeated turn fits and unnecessary silhouette lookups on 28 December 2026

Trio keeps two shortcuts on the opt-in path. The center, wide and
free-roll searches can return the same four floating-point parameters.
After an unsuccessful normal fit, skip the same start within that search.
The two images, stencil, goal and update sequence must still be identical.
Keep distinct bit patterns, including a change of one ULP or signed zero,
and never reuse an accepted fit, a different phase or a preceding pair.

When only a stationary display mask is present, use its bits directly.
The foreground and expanded-neighborhood paths retain the joint lookup.
The replacement rules, fractional weights and stationary tests stay in
place. The control compares both sides of each strip, including the tap
addresses after replacement.

In the 720p Crown turn at index 1, three searches returned the same start
and all three fits failed after 15 updates each. Repeating the two omitted
fits on the host confirmed both failures. No other start repeated in
the two timing packets or the border controls. At 1080 all six turns
used the direct mask lookup. At 720 the wide turn kept its expanded
neighborhood.

The isolated strip test used each active turn's mask and tap locations.
Each arm visited 64 clear strips and 64 marked strips per turn in both
orders. The scalar host, v73 and v81 agreed on every output checksum.
On v73 the clear and marked groups used 12.64% and 2.95% fewer cycles
at 720.
At 1080 the savings were 16.09% and 3.36%. These are costs of the strip
dispatcher with visibility checks, excluding fit and plan construction.

Separately, a host audit of fit suppression alone repeated each
omitted start and checked that it still failed. There were 13 starts
across ten synthetic pairs and four across three recorded pairs. The
extra 336 pairs had none. Flags, output checksums and RGB scores
matched the frozen controls on all 3,294 phases from 1,875 pairs.
The combined worker passed the sanitizer checks and the v73 and
v81 simulator suites at both heights.

The paired offscreen runs compared Keel with Trio. All 3,808
output checks matched across 2,968 calls, and both serial models agreed
on all 5,936 timing records with zero or 2 ms reserved for other work.
Times are milliseconds per call. The app and display are outside the
measurement. Late counts misses at the actual cadence. Reserve counts
calls that leave less than 2 ms.

For the original 41 pairs at 60 Hz ×2 each row covers 287 calls per arm.
Mixed p95 uses 147 calls after excluding the clean and held controls.

| Height | Cache | p50 | p95 | p99 | Peak | Mixed p95 | Late | Reserve |
|---|---|---|---|---|---|---|---|---|
| 720 | default | 6.537 → 6.552 | 8.388 → 8.785 | 9.014 → 9.042 | 9.395 → 9.131 | 8.922 → 8.969 | 0 → 0 | 0 → 0 |
| 720 | paired | 6.700 → 6.680 | 8.475 → 8.510 | 9.407 → 9.190 | 10.079 → 9.708 | 9.100 → 9.011 | 0 → 0 | 0 → 0 |
| 1080 | default | 10.606 → 10.613 | 14.398 → 14.095 | 15.546 → 15.466 | 20.121 → 15.631 | 15.359 → 14.654 | 1 → 0 | 8 → 7 |
| 1080 | paired | 10.785 → 10.787 | 14.261 → 14.505 | 15.643 → 15.606 | 15.765 → 15.764 | 15.394 → 14.808 | 0 → 0 | 10 → 10 |

At 1080 with paired cache the median change across all 41 pairs was
−0.028 ms. For the seven pairs that used the direct mask lookup it was
−0.113 ms. Seventeen gains and four losses across the 41 pairs exceeded
the difference between Keel repeats. The median for index 23 fell from
15.637 to 15.604 ms. The peak moved by less than 0.001 ms. The ×3 and
×4 medians on the longer controls moved from 21.308 to 21.194 and
25.803 to 25.851 ms. Neither missed its reserve.

The default 1080 Keel peak at index 31 included 6.902 ms outside the
worker owner. The worker took 13.219 ms on that call. The disappearance
of this one miss cannot be credited to either change.

For the six demanding turns each row covers 42 calls per arm, with
two turns at each cadence. The longest calls have the longest periods.

| Height | Cache | p50 | p95 | Peak | Late | Reserve |
|---|---|---|---|---|---|---|
| 720 | default | 15.371 → 14.765 | 16.532 → 16.203 | 16.648 → 16.504 | 0 → 0 | 7 → 7 |
| 720 | paired | 15.496 → 14.939 | 16.715 → 16.427 | 16.818 → 16.771 | 0 → 0 | 7 → 7 |
| 1080 | default | 24.480 → 23.848 | 27.948 → 27.307 | 28.079 → 27.444 | 21 → 21 | 28 → 28 |
| 1080 | paired | 24.815 → 24.055 | 28.303 → 27.579 | 29.130 → 27.622 | 21 → 21 | 28 → 28 |

On the 720 ×2 turn with repeated starts, the paired search median
fell from 10.828 to 9.781 ms and the call median from 16.184 to
14.944 ms. The smallest paired margin rose from 0.115 to 1.550 ms.
The second ×3 and both ×4 medians also improved beyond the difference
between the Keel runs. The first ×3 and first ×4 turns had higher
individual peaks. The first ×3 peak included 1.210 ms outside the owner.

At 1080 all six turn medians fell by more than the difference between
Keel repeats at both cache settings. The paired median change was
−0.548 ms per turn, including −0.564 ms in drawing. The ×2 medians
went from 21.876 to 21.572 and 20.220 to 20.093 ms. The ×3 medians
went from 26.553 to 26.046 and 24.101 to 23.512 ms. At ×4 the changes
were 28.174 to 27.519 and 25.526 to 24.736 ms.

Retain both changes on the opt-in route. The largest paired overrun
at 1080 fell from 5.418 to 5.054 ms. Both ×2 turns and the first ×3
turn still missed every deadline at that height. No hold missed its
period or had to wait for a preceding turn.

Kit SHA-256

- trio1 `0a1ccf3d4d3c06391a282c1c10c892af65c7cca56802647d0e5162cdc4c02eaf`
- trioroll1 `b13394c7522144fa87bd7b998c1cede5704cec89933b306b5ae495c441e7ad34`

### Bounding turn search and specializing narrow strips on 28 December 2026

Arch keeps the same output on the opt-in path while reducing three
pieces of the work on a fast turn.

- Rank camera starts from the outside of their sampling disc. The integer
  terms are nonnegative and every tie retains the incumbent. Stop at its
  cost, keeping distinct starts and the same order of candidates.
- Skip entire outside columns of a bounded rotation fit only when both
  image borders lose them, retaining the original parity of each column.
  The limit follows from the minimum horizontal displacement after the
  two Newton steps. The fit remains in its previous bounded domain.
- Specialize narrow bilinear strips over a local plan with no acceleration.
  Preserve the curved travel intervals, both tap roundings and all
  visibility checks. Sharpened projections, quarters and other shapes
  retain the general dispatcher.

At 720 and 1080 the isolated v73 checks found respectively 28.35% and
26.81% fewer cycles ranking the larger disc, 5.56% and 6.37% fewer
updating bounded fits, and 3.50% and 7.13% fewer on clear strips.
The marked strips saved 1.11% and 1.87%. The ranking test covered both
disc sizes, equal candidates and clipped sites. The fitting test matched
each accumulated equation on the same target. A separate host check
probed 1,968,896 and 1,987,776 sites discarded by the column bound.
All were outside the visible horizontal range. Both full scalar models,
the sanitizer controls and the v73 and v81 suites passed.

An alternative kept the initial guide if the sparse and dense fits
agreed within two pixels at nine sites. On the original 1080 turns
this improved overall RGB yet added 469 severe object errors and 37
severe HUD errors. On the reversed or reflected variants it added
34 severe HUD errors. All six affected phases lost HUD accuracy. Keep
the subsequent independent search.

On the handheld all 3,808 image checks matched Trio. The independent
serial calculations agreed on all 2,968 calls both without a reserve
and with 2 ms reserved. The values below are milliseconds per offscreen
call. Each row on the 41 fixed pairs at 60 Hz ×2 covers 287 calls per arm.
The mixed p95 excludes the clean and held pairs.

| Height | Cache | p50 | p95 | p99 | Peak | Mixed p95 | Late | Reserve |
|---|---|---|---|---|---|---|---|---|
| 720 | default | 6.542 → 6.557 | 8.409 → 8.321 | 8.983 → 8.945 | 9.448 → 9.135 | 8.895 → 8.779 | 0 → 0 | 0 → 0 |
| 720 | paired | 6.696 → 6.699 | 8.537 → 8.863 | 9.168 → 8.996 | 9.285 → 9.049 | 9.052 → 8.953 | 0 → 0 | 0 → 0 |
| 1080 | default | 10.598 → 10.658 | 14.210 → 14.082 | 15.462 → 15.431 | 15.541 → 15.665 | 14.712 → 14.404 | 0 → 0 | 8 → 7 |
| 1080 | paired | 10.796 → 10.769 | 14.333 → 14.460 | 15.624 → 15.684 | 15.678 → 15.720 | 15.014 → 14.696 | 0 → 0 | 9 → 8 |

At 1080 the median paired change across all 41 pairs was +0.013 ms.
Ten gains and fourteen losses exceeded the difference between Trio
repeats. The median at index 23 increased from 15.622 to 15.680 ms.
It set the paired peak in both arms. For the longer paired controls
the ×3 median fell from 21.193 to 21.099 ms and the ×4 median rose
from 25.769 to 25.869 ms. Neither missed its reserve.

The six demanding turns cover 42 calls per row and arm. Late and
reserve counts use the period of each pair.

| Height | Cache | p50 | p95 | Peak | Late | Reserve |
|---|---|---|---|---|---|---|
| 720 | default | 14.714 → 14.581 | 16.264 → 16.022 | 16.472 → 16.424 | 0 → 0 | 5 → 2 |
| 720 | paired | 14.928 → 14.752 | 16.367 → 16.289 | 16.496 → 16.987 | 0 → 0 | 7 → 5 |
| 1080 | default | 23.811 → 23.555 | 27.268 → 26.606 | 28.119 → 26.688 | 21 → 21 | 28 → 24 |
| 1080 | paired | 24.179 → 23.476 | 27.468 → 26.839 | 27.611 → 26.952 | 21 → 21 | 28 → 24 |

At 720 the smallest paired margin improved from 0.738 to 1.679 ms.
The largest paired call was a ×4 turn. The first ×3 and the second
×4 turns had higher peaks in the paired cache.

At 1080 all six turn medians fell by more than the difference between
Trio repeats in both caches. The paired median change was −0.431 ms
per turn, including −0.146 ms in search and −0.304 ms in drawing. The
×2 medians dropped from 21.584 to 21.308 and 20.032 to 19.780 ms.
The ×3 medians fell from 25.885 to 25.629 and 23.574 to 22.988 ms.
At ×4 the changes were 27.464 to 26.762 and 24.693 to 23.944 ms.

Keep Arch for the demanding turns, with mixed results on the fixed
pairs. The paired peak on the second 1080 ×2 turn worsened from
20.208 to 20.896 ms. The worst overrun remained on the first one
and fell from 5.878 to 5.646 ms. Each of those calls included over
1 ms outside the owner. Both ×2 turns and the first ×3 still missed
every deadline. No held control was late.

Kit SHA-256

- arch1 `e71b55723632f14ad9a94a15a84a444d324195467a0f9434628c15908a4da7cd`
- archroll1 `85ec6eb410496d785cc9e40fbb6ab55f2eff3c5e3bea94f6d84b184834a72d06`

### Protecting foreground tiles during fast turns on 28 December 2026

Fjord uses the existing fitted camera in clear background tiles on the
opt-in foreground path. It needs a valid, continuous general fit on a
large turn, including roll, and a rejected foreground mask. It does not
paint the rejected object. Every stationary overlay word and every
nonzero foreground cell excludes its own 32-pixel tile and two surrounding
rings. The original vote remains on partial bottom tiles and wherever
the integer local plan already describes the camera displacement at
tile center. Foreground paint, translation, partial or rim fits and
direct whole-frame projection keep their earlier paths.

The first attempt protected one ring. Eleven moving-object phases lost
RGB accuracy even though their complete pictures improved. With two
rings, a reflected 1080 turn still added 780, 845 and 339 severe object
errors in its three phases. All three losses were on the cropped bottom
row. A reversed turn also changed 96 moving-object pixels in two tiles
whose center motion already matched the camera. The guarded version
retains the earlier vote in both situations.

The [independent turn replay](../turns/README.md#independent-turns-with-foreground-objects)
matched every changed score in the additional schedule. Both scalar
models, host sanitizer runs and v73 and v81 QuRT checks passed.

These are host scores against native hidden phases. MAE includes every
pixel in each **changed phase**. The denominator shows how frequently
the change applies. No output from either arm is reused as an endpoint.

| Input | Height | Changed / available | RGB MAE | Severe fixed | Severe added |
|---|---:|---:|---:|---:|---:|
| Original procedural turns | 720 | 102 / 1,941 | 22.0630 → 21.4686 | 652,646 | 47,627 |
| Original procedural turns | 1080 | 139 / 1,941 | 22.5621 → 21.4959 | 4,108,786 | 169,405 |
| Additional turn schedule | 720 | 8 / 192 | 27.5001 → 27.2391 | 31,671 | 2,039 |
| Additional turn schedule | 1080 | 28 / 192 | 24.7058 → 23.7544 | 797,405 | 52,157 |
| Further recordings | 720 | 2 / 590 | 15.6096 → 11.5700 | 25,762 | 2,056 |

Both changed recorded phases are from one pair in live/s100, frames
27 to 30. The other 1,786 recording targets and 918 forest and town
targets had no eligible changes. Ten rejected-overlay or rejected-only
cases in the [Station histories](../turns/station/README.md) all
exceeded the camera residual limit. These screens use the preexisting
per-pair flags, with endpoint and baseline CRCs rechecked where a
change was possible. No independent 1080 gameplay sequences establish
how often this visual benefit occurs there.

Across the 279 changed phases, net severe errors fell by 5,342,986 for
RGB, 8,528,970 for temporal changes and 671,792 for spatial gradients.
For each phase, RGB and temporal totals and their severe counts never
increased in the full image or the labeled moving object. Every
procedural stationary strip was identical. Moving objects changed in
65 phases. They gained 381,346 net severe RGB fixes.

Not every edge improved. Use the actual final pixel difference mask
on each phase. Count adjacent gradients with one changed endpoint
at the boundary and with two changed endpoints inside. Boundary
severe errors fell by 297,324 overall, with 18 phase-level increases.
Inside the repair, severe errors fell by 374,468, with 71 increases.
Across all object regions severe gradients fell by 20,558, counting
five extra boundary losses where only the opposite end of the gradient
was changed. On the additional 1080 turns severe object gradients rose by 23
despite a drop of 6,016 severe RGB errors. The isolated gradient
increase came from one translucent object. Labels are available only
on the procedural turns. The two recorded targets together lost
240 severe boundary and 2,258 severe interior errors.

The recording gives limited evidence about stable overlays. Only 44
of 921,600 positions kept all three channels within two levels of the
first image across all four pictures. None changed in either output.
There was no complete 3×3 patch meeting that criterion. Among 6,490
positions where just the two endpoints agreed within two, the repair
fixed 181 severe RGB errors and added seven across the two phases.

#### Fixed and rolling device checks

Seven repetitions in both cache settings matched all 3,808 expected
output checks in 2,968 offscreen calls. On fixed cases both workers had
the same checksums. In the rolling test, nine phases at 720 and twelve
at 1080 changed as predicted. Both serial models agreed for all 5,936
costs, with zero or 2 ms reserved for other work. No measurement here
includes app or display timing.

Times are milliseconds from Arch to Fjord. Late counts period misses.
Reserve counts calls leaving under 2 ms. Each fixed row contains 287
calls per arm over 41 pairs at 60 Hz ×2. The mixed p95 excludes held
and clean pairs.

| Height | Cache | p50 | p95 | p99 | Peak | Mixed p95 | Late | Reserve |
|---|---|---|---|---|---|---|---|---|
| 720 | default | 6.567 → 6.535 | 8.593 → 8.371 | 8.889 → 8.826 | 9.126 → 9.012 | 8.819 → 8.779 | 0 → 0 | 0 → 0 |
| 720 | paired | 6.719 → 6.742 | 8.648 → 8.514 | 9.007 → 8.972 | 9.044 → 9.118 | 8.925 → 8.957 | 0 → 0 | 0 → 0 |
| 1080 | default | 10.658 → 10.640 | 13.994 → 14.016 | 15.434 → 15.496 | 15.668 → 15.650 | 14.493 → 14.401 | 0 → 0 | 7 → 7 |
| 1080 | paired | 10.826 → 10.829 | 14.214 → 14.426 | 15.726 → 15.596 | 15.780 → 15.696 | 15.495 → 15.146 | 0 → 0 | 9 → 9 |

At 1080 in the paired cache, seven median gains and thirteen losses
exceeded the difference between repeat Arch measurements. The median
change was +0.015 ms. The slowest pair, index 23, went from 15.689 to
15.587 ms at the median. The ×3 and ×4 controls kept their full
reserve. Their joint paired maximum rose from 25.928 to 26.066 ms.

Each turn row covers six pairs and 42 calls per arm at their respective
periods. With 42 calls the nearest-rank p99 is the peak.

| Height | Cache | p50 | p95 | Peak | Late | Reserve |
|---|---|---|---|---|---|---|
| 720 | default | 14.545 → 14.603 | 16.055 → 16.082 | 16.094 → 16.790 | 0 → 0 | 2 → 2 |
| 720 | paired | 14.854 → 14.747 | 16.238 → 16.262 | 16.335 → 16.659 | 0 → 0 | 7 → 7 |
| 1080 | default | 23.174 → 23.025 | 26.548 → 26.487 | 26.586 → 26.644 | 21 → 21 | 21 → 21 |
| 1080 | paired | 23.440 → 23.248 | 26.827 → 26.870 | 27.693 → 27.609 | 21 → 21 | 24 → 21 |

At 720 all six paired median changes stayed within the difference between
Arch repeats. The smallest margin fell from 1.037 to 0.866 ms on the
second ×2 turn. At 1080 five of the six turn medians improved beyond
that difference in each cache and the remaining one stayed inside it.
The paired changes at ×2 were 21.284 to 21.239 and 19.787 to 19.739 ms.
At ×3 the medians changed from 25.578 to 25.604 and 22.994 to 22.728 ms.
At ×4 they went from 26.780 to 26.676 and 24.021 to 23.763 ms.

Both 1080 ×2 turns and the first ×3 turn still missed every period.
The ×3 peak in that pair went from 25.767 to 26.348 ms. The largest
period overrun stayed on the first ×2 turn and rose from 4.791 to
4.884 ms. In these two calls the owner time fell from 21.311 to 21.149
ms and time outside the owner rose from 0.146 to 0.402 ms. No held
control was late. Reserving 2 ms made three held controls wait in the
paired Arch replay and none with Fjord.

Keep Fjord on the opt-in path for its image improvements. The timing
differences vary across cases, and a single changed recording pair
cannot establish a typical benefit.

Kit SHA-256

- fjord1 `7d7ab21061d1f5f69bc6740305c0c356cc3c50dc1cca30d6bd119f266f630694`
- fjordroll1 `20f93f45c8f18ee4e8f4352d05b2ae8ab95b40cd73f38ef9d0409918c8562938`

### Reusing the camera fit lattice on 28 December 2026

Ridge keeps the same quarter-grid taps, sample order, coefficients and
accumulation order as Fjord. Each solver lane advances by four rows, so
the row parity repeats. The column parity starts at the lattice offset
and changes even across skipped samples. The general model without
twist now dispatches once per sweep. The bottom tap still clamps on a
rounding tie. Axial, depth and twisted models retain their own equations.

An isolated v73 sweep on deterministic random grids replayed parameters
from the fixed set and the turns, plus all six shapes, clipping and
lattice offsets. All 693 sweeps at 720 and 729 at 1080 matched every
matrix and trial loss byte against the direct implementation on the
host and in simulation. Matrix checksums were 2258344619 and 3542102816
at both sites. Lattice reuse alone saved 4.15% and 3.77% of simulated
cycles for the fixed sweeps. Including the model dispatch saved 6.08%
and 5.87% for those sweeps and 9.16% and 7.83% for the turn sweeps.
The scalar models, host sanitizers and v73 and v81 QuRT checks cover
the worker separately.

The same 106 endpoint pairs produced identical cut decisions and 136
full-image phase CRCs per arm and cache on Thor. The 2,968 timed calls
exclude the initial verification run, client creation, transfers and
presentation. Times are milliseconds in `zfn_generate`. Tables show
Fjord → Ridge. Late counts calls over one input period. Reserve counts
calls leaving under 2 ms. Two independent serialized queue calculations
agreed for both budgets on every call.

Each fixed row covers 287 calls per arm at 60 Hz ×2. Mixed p95 omits
the held and clean groups.

| Height | Cache | p50 | p95 | p99 | Peak | Mixed p95 | Late | Reserve |
|---|---|---|---|---|---|---|---|---|
| 720 | default | 6.526 → 6.542 | 8.357 → 8.244 | 8.795 → 8.763 | 8.843 → 8.810 | 8.753 → 8.706 | 0 → 0 | 0 → 0 |
| 720 | paired | 6.704 → 6.702 | 8.496 → 8.515 | 9.014 → 8.982 | 9.061 → 9.021 | 8.968 → 8.942 | 0 → 0 | 0 → 0 |
| 1080 | default | 10.616 → 10.671 | 13.974 → 14.157 | 15.446 → 15.417 | 15.830 → 15.621 | 14.340 → 14.477 | 0 → 0 | 7 → 7 |
| 1080 | paired | 10.827 → 10.771 | 14.475 → 14.205 | 15.685 → 15.736 | 15.845 → 16.211 | 14.647 → 14.573 | 0 → 0 | 7 → 7 |

Of the 1080 paired calls, the 70 first pairs after reset went from
11.970 to 11.944 ms median and 14.012 to 14.074 ms p95. The other 217
calls went from 10.749 to 10.715 ms median and 14.532 to 14.437 ms p95.
The 1080 paired peak on pair 23 worsened by 0.366 ms, leaving only
0.455 ms. Its owner time fell from 15.633 to 15.510 ms while time
outside the owner rose from 0.212 to 0.702 ms. All ×3 and ×4 fixed
controls kept at least 2 ms spare. Their joint 1080 paired peak was
25.945 → 25.950 ms.

Each turn row contains six moving starts and 42 calls per arm. With
42 calls the nearest-rank p99 is the peak. The two held continuations
are scored separately and none missed its period.

| Height | Cache | p50 | p95 | Peak | Late | Reserve |
|---|---|---|---|---|---|---|
| 720 | default | 14.556 → 14.367 | 16.068 → 15.946 | 16.798 → 16.330 | 0 → 0 | 2 → 1 |
| 720 | paired | 14.710 → 14.574 | 16.266 → 16.100 | 16.363 → 16.331 | 0 → 0 | 7 → 2 |
| 1080 | default | 23.044 → 22.980 | 26.616 → 26.404 | 26.976 → 26.599 | 21 → 19 | 21 → 21 |
| 1080 | paired | 23.678 → 23.283 | 26.773 → 26.496 | 27.593 → 26.734 | 21 → 21 | 22 → 21 |

At 1080 paired the first timed repetition went from 23.026 to 23.016 ms
median over six starts. The later six repetitions went from 23.756 to
23.283 ms. Median changes exceeded the difference between Fjord repeats
on five of six turns. Four improved. The second ×3 turn went from
22.692 to 22.810 ms and stayed within its 25 ms period. Both ×2 turns
and the first ×3 turn still missed every paired deadline. The worst
paired deficit fell from 5.457 to 5.235 ms. Keep the sweep optimization
on the experimental path for the improvement in turn costs. These reset
pairs alone cannot establish sustained throughput.

Kit SHA-256

- ridge1 `53e471a91450ea19e25e20886370e26a6dee981ef8b73a931bc6e890ab32da81`
- ridgeroll1 `21e49bf121eff08c65b760d9401a447ec0f8bcf96e093e37bebcc6b352f9787c`

### Reusing the strip setup on 28 December 2026

Inlet selects a strip's two source planes, output plane and stationary
rule once. The single-sided path uses the same setup, including when the
source window starts below the top of the image. In the two-sided path a
matching source word still needs either a matching neighbor four pixels
away or a difference of at least eight between the projected colors in
one or more channels. A direct HVX predicate combines those tests. This
leaves the mode boundary at 60 intact. The new check exercises every
channel, including alpha, with differences of 0, 7, 8 and 255.

At each height the isolated test draws 768 strips in modes 59, 60 and 70
in both versions. Each strip matched byte for byte between versions on
the host and in v73 simulation. The two environments matched checksums
491544950 and 3783297670 at 720 and 1080 respectively.
In mode 70 all 48 isolated v73 comparisons took fewer cycles with Inlet.
Across both execution orders the reduction on clear strips was 6.32% at
720 and 6.65% at 1080. On marked strips it was 1.43% and 1.14%.
The full worker passed host sanitizers, the scalar model and v73 and v81
QuRT checks. The unchanged host path also reproduced every output hash
and camera decision on 384 Cycles pan, walk and still phases across
native and reference inputs. Only the DSP exercises the new vector code.

Thor replayed Ridge and Inlet on the same 106 fixed and turning pairs,
with identical cut decisions and all 136 full-image phase CRCs per arm
and cache. Tables show Ridge → Inlet in milliseconds in `zfn_generate`.
The 2,968 timed calls exclude the initial verification run, creation,
transfers and presentation. Late counts calls over one input period.
Reserve counts calls leaving under 2 ms. Two independent serialized
queue calculations agreed at both budgets throughout.

Each fixed row contains 287 calls per arm at 60 Hz ×2. Mixed p95 omits
the held and clean groups.

| Height | Cache | p50 | p95 | p99 | Peak | Mixed p95 | Late | Reserve |
|---|---|---|---|---|---|---|---|---|
| 720 | default | 6.550 → 6.546 | 8.347 → 8.380 | 8.827 → 8.886 | 8.915 → 9.087 | 8.770 → 8.784 | 0 → 0 | 0 → 0 |
| 720 | paired | 6.706 → 6.708 | 8.465 → 8.487 | 8.984 → 9.006 | 9.144 → 9.034 | 8.865 → 8.893 | 0 → 0 | 0 → 0 |
| 1080 | default | 10.594 → 10.546 | 13.943 → 13.932 | 15.351 → 15.432 | 16.023 → 15.659 | 14.429 → 14.425 | 0 → 0 | 7 → 7 |
| 1080 | paired | 10.759 → 10.728 | 14.337 → 14.410 | 15.627 → 15.745 | 16.384 → 16.026 | 14.580 → 14.591 | 0 → 0 | 7 → 7 |

At 1080 paired, the 70 first calls after reset went from 12.187 to
11.942 ms median and 13.976 to 13.929 ms p95. The next 217 calls went
from 10.701 to 10.670 ms median and 14.482 to 14.471 ms p95. The peak
on pair 23 improved by 0.358 ms while the pooled p95 and p99 worsened
slightly. All fixed ×3 and ×4 controls kept 2 ms spare. Their joint
1080 paired peak was 26.027 → 25.852 ms.

Each turn row covers six difficult starts repeated seven times. With 42
calls per arm, the nearest-rank p99 is the peak. The two held continuations
are separate and all kept 2 ms spare.

| Height | Cache | p50 | p95 | Peak | Late | Reserve |
|---|---|---|---|---|---|---|
| 720 | default | 14.477 → 14.405 | 15.998 → 15.798 | 17.007 → 15.845 | 0 → 0 | 1 → 0 |
| 720 | paired | 14.655 → 14.564 | 16.248 → 15.966 | 16.398 → 16.032 | 0 → 0 | 4 → 6 |
| 1080 | default | 22.978 → 22.849 | 26.294 → 26.247 | 27.123 → 26.374 | 17 → 15 | 21 → 21 |
| 1080 | paired | 23.188 → 22.891 | 26.814 → 26.470 | 27.470 → 27.188 | 21 → 21 | 21 → 21 |

At 1080 paired, the first six timed starts went from 23.136 to 22.781 ms
median. The 36 later starts went from 23.240 to 23.049 ms. Five of the
six per-pair medians improved by more than the difference between Ridge
repeats. Both ×2 turns and the first ×3 still missed all seven deadlines.
The worst ×2 deficit rose from 4.536 to 5.109 ms, with owner time rising
from 21.049 to 21.614 ms. At 720 paired two additional calls missed the
2 ms margin.

#### Repeated camera steps

The separate [Coast run](../turns/README.md#continuous-120-hz-camera-controls)
uses a 25-tick clear turn at three input rates with history across steps.
Each row covers seven starts, then 77, 49 or 35 later calls respectively.
The first run uses the regular schedule with both caches. The
[clocked run](../turns/README.md#replaying-the-supported-source-clock)
uses the supported default cache alone. Each uses the same 52 endpoint
pairs and 92 phase CRCs per arm and cache. CRCs and cut decisions matched
within each run. No queue accumulated and all 1,456 regular and 728
clocked calls kept at least 2 ms spare. Calls were made back to back.

| 1080 cache and schedule | Source | Start p50 | Later p50 | Later p95 | Later peak |
|---|---|---|---|---|---|
| Paired regular | 60 ×2 | 10.286 → 10.241 | 9.958 → 9.824 | 13.095 → 12.946 | 13.148 → 12.967 |
| Paired regular | 40 ×3 | 15.043 → 14.815 | 15.828 → 15.571 | 17.077 → 16.810 | 17.402 → 16.891 |
| Paired regular | 30 ×4 | 20.985 → 20.372 | 19.417 → 18.897 | 22.143 → 21.677 | 22.146 → 21.988 |
| Default clocked | 60 ×2 | 10.176 → 10.029 | 9.774 → 9.680 | 12.850 → 12.766 | 12.924 → 12.860 |
| Default clocked | 40 ×3 | 14.930 → 14.668 | 16.295 → 16.021 | 17.653 → 17.364 | 17.707 → 17.457 |
| Default clocked | 30 ×4 | 20.758 → 20.341 | 20.534 → 19.961 | 23.238 → 22.695 | 24.046 → 23.098 |

At 1080 default with the regular schedule, later medians went from
9.808 / 15.642 / 19.220 to 9.660 / 15.323 / 18.697 ms in rate order.
At 720 paired they went from 5.458 / 7.842 / 10.362 to
5.429 / 7.710 / 10.188 ms. Keep the strip change on the experimental
path for its lower cost on repeated camera motion, especially ×3 and
×4. The reset trials still expose late calls. The short clear path
cannot establish sustained performance on a game or on occluded turns.

Kit SHA-256

- inlet1 `2808ecdc88fd72daf6eca8f142db8784a7e2d8d6e1edd34bcbca5c40285bf24d`
- inletroll1 `305a5c5840696d50c0fb344c48ac04f2f93329a75e32eb1244f5e559b5dd2050`
- coast1 `443db90c772a468a76eb3c1b6eabd8756e9297efb6b845b6ff62cc64276818a5`
- clockdefault1 `b674687f0b9caee320b434ccff280cb3daa07874bdc63fa22409fe60dea3556d`
