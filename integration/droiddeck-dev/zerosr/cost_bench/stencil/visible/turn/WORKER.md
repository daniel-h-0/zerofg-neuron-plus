# Offscreen delivery through the production GPU adapter

The tested adapter is the patched DroidDeck `framegen_zerofg.cpp` from the
5e3228a standalone build. The fixture checks its source and header
fingerprints, compiles the actual adapter and uses the production dual-path
ZeroFG library. `DD_ZERO_REPLAY` permits a missing renderer cache provider.
The GPU selector sees the real driver on Android. These are private
offscreen replays without a swapchain, display, game renderer or NPU.

Both trials compare the optimized GPU dispatch build to the separate
camera opt-in on Adreno 740. Each uses ABBA on system and BAAB on Turnip.
Every process independently checks the driver, active shaders, source
pixels and group completion. The worker primes A, processes B, records
each slot, submits one group, waits for the completion fence and commits
history. No validation readback occurs during a timed train. The final
group is checked after the train against a separately graded traversal.
Full image scores refer to the graded pass. The adaptive pass logs the
actual slots and timestamps without a separate image score.

## Repeated endpoints

`worker.json` grades two 1080p pairs, an ordinary captured texture in
generated motion and a synthetic yaw turn. Each alternates direction for
24 periods with one history. The replay requests three equal-spaced
inserts every 33.33 ms at 120 Hz. Each reported cell has two launches.
All 384 planner decisions admitted the three inserts, including period
zero. All groups finished inside the source period. All steady groups
missed the nominal first-slot target of 8.33 ms. A fence time includes
scheduling slip, CPU recording and the GPU batch. It does not show when
the display could have presented an image with the separate pacer.

| Source and period | System before / camera, ms | Turnip before / camera, ms |
| --- | ---: | ---: |
| Ordinary steady | 12.74 / 12.90 | 10.23 / 10.33 |
| Yaw first | 5.23 / 10.77 | 4.85 / 8.44 |
| Yaw steady | 16.20 / 16.28 | 12.40 / 12.62 |

Only the first yaw group changed. Its three phases improved from 46.317
to 7.407 / 7.406 RGB MAE. Pair-specific initialization matters. The first
figure excludes engine startup and the earlier validation pass.

## Changing angle and source cadence

`sweep.py` generates six successive intervals. Yaw speed changes and roll
reverses direction. The central one matches the signed 1080p yaw case at
all five original exposure times. Seven input views and 18 withheld
targets supply a forward and reverse traversal twice. One steady 30 Hz
pass is followed by an independent 30 → 60 → 30 Hz pass of 6, 8, and 10
intervals. The latter requests the actual capacity from `zfg_plan` and
uses the adapter's implicit time-based phases. No external pacer is used
in these two tests.

| Period | System before / camera, ms | Turnip before / camera, ms |
| --- | ---: | ---: |
| Initial | 5.06 / 10.41 | 4.86 / 8.25 |
| Steady | 15.84 / 15.89 | 12.21 / 12.33 |

The initial group alone changed. Its RGB MAE fell from 46.050 to
6.334 / 6.333. All steady 30 Hz groups missed a nominal 8.33 ms first
slot. Both system builds also missed 16.67 ms in 13 of 46 steady groups.
Every fixed-rate group finished inside 33.33 ms. In the rate-changing
run all eight independent plans had the same generated counts,
`333333333311111113333333`. They retained three inserts for four
intervals after acceleration and one for three intervals after slowing.
Both system builds finished late against the 16.67 ms period eight times
across the two repetitions each. Neither Turnip build crossed the source
period. See `sweep-results.json` for planner decisions and fence tails.

## Separating readback from interpolation

In the first trial each Turnip process took about 53 seconds. More than
50 seconds elapsed outside setup, preflight rendering and the paced
trains. The second trial grades the same three mapped images directly and
after one copy into ordinary CPU memory, comparing every score and CRC.
The table uses eight samples per driver. The copied time includes the
copy, CRCs and CPU scoring. Both omit the transfer into staging.

| Vulkan host-visible staging | Direct median | Copied median |
| --- | ---: | ---: |
| System, flags 15, cached | 91.4 ms | 94.5 ms |
| Turnip, flags 7, uncached | 1,034.8 ms | 105.5 ms |

The bench can avoid repeated CPU reads of uncached mappings. These costs
are outside the playback path. The second test still performs two
direct reads for attribution.

## Reproduce

Use the paired build from the [turn study](README.md) and a separate
`ADAPTER` checkout with the patched, matching Android integration and
driver loader. The build scripts only prepare local files. Leave out
`--ndk` and point the paired input to the host build for a short
llvmpipe rehearsal. A device run requires a separately coordinated
owner. The scorers need the corresponding retained runs and verify the
exact payload manifests, including the two driver helpers.

```bash
python3 -B worker.py "$ADAPTER" "$WORK/android" "$WORK/clips/clip-1080.gz" "$WORK/worker" --ndk "$ANDROID_NDK_HOME"
python3 -B sweep.py "$STUDY" "$ADAPTER" "$WORK/android" "$WORK/sweep" --ndk "$ANDROID_NDK_HOME"
python3 -B worker_score.py "$REPEATED" | cmp - worker.json
python3 -B sweep_score.py "$CHANGING" | cmp - sweep-results.json
```

The separate [GPU scheduling trial](PLANNER.md) addresses over-requesting
during the faster section while keeping the engine fixed.

The separate [continuation study](continuation/README.md) measures
why the first camera correction disappeared on the next interval,
the losses on edited panels and the later-phase cost of preserving
uncovered pixels at the edge of a turn.
