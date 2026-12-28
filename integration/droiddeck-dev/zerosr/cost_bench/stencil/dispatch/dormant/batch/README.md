# Coalescing Vulkan descriptor updates

This experiment keeps the [combined camera and setup path](../ECO.md)
and every shader unchanged. It collects the descriptor writes that
already occur during setup or recording and sends up to 24 at a time
to `vkUpdateDescriptorSets`. The bound fits the ordinary dynamic
writes in one call per phase. A longer sequence, including initialization
of multiple descriptor sets, flushes each full batch and then its tail.

All Vulkan write structures and associated buffer and image records
stay in local storage. No pointers, handles or cache of prior writes
survive the synchronous call. This does not change resource ownership,
descriptor slot rotation, recording order, abandonment or submission
rules. The [candidate patch](updates.patch) requires the exact measured
source and is separate from the build option.

## Host checks

A trace records every write in API order. Buffer records include the
offset and range. Image records include the sampler, view and layout.
Each handle maps to a label on first appearance within a process,
keeping identity relationships while avoiding process-specific raw
handles. The trace also rejects unexpected pointers, copy operations,
array writes and invalid binding counts. Equal normalized traces alone
could hide a consistent relabeling of resources. Compare all setup
and compile counts, outputs and rejection results as well.

The [14 cases](quiet-traces.json) reproduce the pre-camera measurements
on the combined source using software Vulkan with synchronization
validation. They cover 720p and 1080p, active and inactive halo, packed
crop and four rejected crop requests. Every ordered payload and
frame checksum matched. The 66,172 one-write calls became 2,832 calls
with the same 66,172 writes. The totals include initialization in every
process, even for rejected inputs. Call counts alone cannot establish
a CPU or GPU speedup.

## Reproduction

Use the [same inputs](../ECO.md#offline-reproduction) and the shared
CPU slot wrapper. Set `CURRENT` to the combined dual-path export,
`OUT` to a fresh work area and `DD` to the pinned DroidDeck source.
Set the Vulkan ICD to llvmpipe and enable synchronization validation
as in the [dispatch setup](../../README.md). Run from this folder.

```bash
set -eo pipefail
python3 -B test_pool.py
python3 -B pool_probe.py "$CURRENT" "$DD" "$OUT/android" --ndk "$ANDROID_NDK_HOME"
for guard in normal halo crop; do
    for arm in one many; do
        args=()
        if [[ $arm == one ]]; then args+=(--base); fi
        if [[ $guard != normal ]]; then args+=(--guard "$guard"); fi
        python3 -B pool_probe.py "$CURRENT" "$DD" "$OUT/batch-$arm-$guard" "${args[@]}"
    done
done
python3 -B pool_host.py "$OUT" | cmp - quiet-traces.json
python3 -B pool_report.py "$SAVED_RESULTS"
```

## Device decision

The [private packet](pool.sha256) reuses both earlier combined Android
programs as exact controls. Only the two new programs need building.
Both the stripped binary checks and the in-memory comparison of all
14 ordinary and optimized shader modules must pass. The independent
rebuild can differ only in its GNU linker build ID.

Seed a private cache per height and driver, then compare four fresh
pairs with the same restored shader set. Start with the control,
candidate, candidate and control on System. Use the opposite order on
Turnip. Four seeds and sixteen pairs require 36 distinct processes.
The comparison checks order, every frame against the earlier driver
fingerprints, and the chain of both saved files. Report per-launch
setup, setup plus two first-use calls, teardown and warm recording and
GPU times by factor. A warm launch contributes one median observation.

The setup and combined paired medians must improve in all four cells,
including both order splits. The paired median for warm recording
pooled across factors must not increase in any cell. This is a
screening criterion. A candidate must also pass review of the
individual factor results, GPU timings and full Android builds.

## A740 decision, 28 December 2026

Keep the existing calls. [All 36 processes](pool-device.json) matched
the reference frames and the two independent file histories. Both
staged Android libraries also retained 1,472 dynamic symbols. The
restored startup screen failed. Only seven of sixteen paired starts
improved.

The differences are trial minus control in microseconds. Setup covers
CPU initialization. Combined includes both first-use recordings.
Warm recording and GPU columns pool the six warm groups per process
before comparing matched launches. Use the receipt for both orders,
each factor and teardown.

| Driver | Height | Setup | Combined | Faster starts | Warm recording | Warm GPU |
|---|---:|---:|---:|---:|---:|---:|
| System | 720 | +24.09 | −2.19 | 2 / 4 | +1.08 | +5.79 |
| System | 1080 | +7.16 | +2.66 | 2 / 4 | −3.01 | −2.49 |
| Turnip | 720 | −16.59 | −14.95 | 3 / 4 | +1.25 | +0.85 |
| Turnip | 1080 | +45.05 | +113.83 | 0 / 4 | −1.06 | +3.39 |

All four Turnip 1080p combined launches were slower. Median GPU
changes varied by factor and program order, despite identical shader
bytes. The measured driver calls are already inexpensive in this
path. A smaller count does not justify the extra stack storage and
code here.
