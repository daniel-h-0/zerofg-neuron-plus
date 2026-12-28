# Omit setup work when a pass cannot run

This private experiment uses the measured Auto GPU path at the
[integer-center export](../README.md#reusing-the-center-tap). The old
control is the exact earlier program, including its cache provider.
The candidate changes three sites in the optimized context only.
All shader bytes, driver selection, plain fallback, cache file policy
and experimental settings stay the same.

* The encoder accepts crop only for packed A2B10G10R10 input and
  rejects other formats before recording. Build crop once when
  configuring that input format. A packed output by itself has no
  bearing on this decision.
* The halo pass runs only when product bit 512 is set. With that bit
  clear, omit the pipeline and its two per-phase sampled-image writes.
  The retained setup loops visit only allocated descriptor sets.
  The bit is fixed for the context. The HUD switch can only alter
  bit 64. The optional halo pass still works when bit 512 is enabled.
* On ordinary RGBA input this takes the setup count from 14 to 12.
  The number of image descriptor writes in the paired path goes from
  10, 18, 26 to 8, 14, 20 for ×2, ×3, ×4. The first ×2 and ×4 calls
  still compile two pipelines and one pipeline respectively. All
  subsequent measured calls compile none.

The [combined study](ECO.md) repeats this comparison with the paired
camera search included. To use the earlier control below, set
`CURRENT` to the opt-in dual-path export and recover its predecessor.

```bash
python3 -B ../restore_whole.py "$CURRENT" "$OUT/whole"
WHOLE="$OUT/whole"
```

## Software checks

The [software receipt](quiet-software.json) omits wall time and PIDs.
The ordinary workload uses 28 fresh processes. Both programs matched
all 140 frame checksums from the earlier host control, including four
migrations from the old program's restored cache into the candidate.
Mesa llvmpipe is used for rendering. The simulated driver selects only
the cache folder, and the software-only override enters the measured
dispatch implementation. These tests cannot estimate Android latency.

The extra controls use 24 launches and both heights. In 80 more frame
observations the candidate matched the control, including a packed
input with one pixel of padding on every side and an active crop
starting at (1,1). Reenabling halo changed the reference pictures in
every group, and the candidate matched those changed pictures. Each
individually live pipeline brought setup to 13 and both together to
14. All eight attempts at a padded RGBA crop returned unsupported
without a descriptor write. These controls run with synchronization
validation. The negative case expects rejection before recording.

## Reproduction

Use a fresh private output folder. Set `WHOLE` to the exact production
integer-center Auto export, `DD` to the pinned DroidDeck source and
`VK_DRIVER_FILES` to the llvmpipe ICD. Use the shared CPU slot wrapper
for the build and run. Match `LP_NUM_THREADS` to the allocated share.
From this directory, in Bash,

```bash
python3 -B test_quiet.py
for arm in lean base; do
    flags=()
    name=lean
    if [[ $arm == base ]]; then flags=(--base); name=whole; fi
    python3 -B quiet_probe.py "$WHOLE" "$DD" "$OUT/quiet-$name-host" "${flags[@]}" || exit 1
    for gate in crop halo; do
        python3 -B quiet_probe.py "$WHOLE" "$DD" "$OUT/quiet-guard-$arm-$gate" \
            --guard "$gate" "${flags[@]}" || exit 1
    done
    python3 -B quiet_probe.py "$WHOLE" "$DD" "$OUT/quiet-$name-arm" \
        --ndk "$ANDROID_NDK_HOME" "${flags[@]}" || exit 1
done
export VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation
export VK_LAYER_ENABLES=VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT
python3 -B quiet_host.py "$OUT" --run > "$OUT/quiet.json"
cmp "$OUT/quiet.json" quiet-software.json
python3 -B quiet_report.py "$QUIET_CAPTURE"
```

The Android check compares each stripped program against
[the private packet](quiet.sha256), allowing only the GNU build ID
difference from a different build directory. The owner-run comparison
uses 84 process launches. It rotates cache disabled, empty and restored
conditions across three repetitions per driver, height and program.
An independent seed per program precedes each group. The last launch
on each driver and height opens the earlier program's restored file
with the candidate. Before and after each process, check both file
identities, including the sibling driver's file. The older all-effects
cache must stay untouched.

For each launch, combine the CPU time for setup and the first ×2 and
×4 recording. Compare within matched launches. Measure warm command
recording and GPU time separately for each multiplier. Each warm
launch contributes one observation per multiplier, averaging the two
cycles. Driver versions, program IDs, order, first-use counts and
fingerprints against the earlier all-effects receipt must all match.
These private timings do not measure presentation or scanout.

## A740 result, 28 December 2026

[All 84 processes](quiet-device.json) returned the same image
fingerprints as the earlier driver controls. The 36 paired startup
observations all improved. Deltas below are medians of matched
observations for setup plus the first ×2 and ×4 recording, in
milliseconds. Negative means faster. The last column gives the
candidate's absolute time when opening the control's old file.

| Driver | Height | Disabled | Empty | Restored | Prior file |
|---|---:|---:|---:|---:|---:|
| System | 720 | −42.25 | −30.45 | −0.292 | 4.821 |
| System | 1080 | −31.40 | −30.83 | −0.194 | 5.295 |
| Turnip | 720 | −56.11 | −55.56 | −0.126 | 2.303 |
| Turnip | 1080 | −65.33 | −62.84 | −0.165 | 2.811 |

The fresh driver files fell from 252,993 to 230,511 bytes on System
and from 175,533 to 145,757 on Turnip. Opening the prior files left
their sizes unchanged. Each launch preserved the other driver's file.
This needs no cache policy change.

Warm recording medians improved in ten of twelve driver, height
and multiplier combinations. The two slower cells were Turnip 720p
×4 by 0.312 µs and Turnip 1080p ×3 by 0.104 µs. The paired median
GPU changes ranged from −8.72 to +6.17 µs. Attribute the consistent
gain to setup. A steady GPU gain is unproven.

```bash
python3 -B quiet_report.py "$SAVED_DEVICE_RESULTS" | cmp - quiet-device.json
```

The [separate descriptor comparison](batch/README.md) keeps the
combined camera and setup changes fixed. Sending several writes in
each call preserved the checked frames but failed the restored
startup and warm recording criteria. Keep the existing calls.
