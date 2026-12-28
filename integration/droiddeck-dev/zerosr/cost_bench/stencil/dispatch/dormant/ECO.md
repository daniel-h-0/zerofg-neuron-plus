# Paired camera shifts with the reduced setup path

The [opt-in export](../../../../app/gpu/README.md#optional-reallyzero-auto-dispatch)
combines [paired camera shifts](../camera/SCOPE.md) with
[conditional crop and halo setup](README.md). The earlier experiment
measured each change separately. This comparison repeats the startup,
cache and migration checks using the actual combined source.

## What changes

The two candidate executables are the only changes from the
[earlier packet](quiet.sha256) to the [combined packet](eco.sha256).
Both compare against the integer-center export. The combined source
includes the original seven modules alongside the seven optimized
modules, including separate camera binaries. Both copies have to
survive linking and stripping. The added camera symbol is local.

Only the optional Auto path on Adreno 740 driver versions
`8 / 2150252597` and `18 / 109457507` can select this combination.
The profile, driver, cache mode, SR and Neuron+ routes stay unchanged.
The ordinary branch remains available in the same binary. In a build
without `ZERO_GPU_DISPATCH=1` neither the optimized shaders nor the
reduced setup branch is included.

At the same time, the [earlier recording controls](../README.md)
keep their exact sources. The recovery command first verifies the whole
combined tree, then removes only the added camera files, binding and
private linkage in scratch. It reverses the measured setup patch there
and verifies the older integer-center digest. The startup tools can
then reconstruct the initial ABI-clean version. A changed source,
patch or target tree fails the check.

## Offline reproduction

Use the [dispatch prerequisites](../README.md#reproduction), a fresh
external work folder, the pinned ZeroFG and DroidDeck sources, and the
shared CPU slot wrapper. Run from this directory. Keep the Android
toolchain and isolated driver configuration from the prior study.

```bash
set -eo pipefail
GPU=../../../../app/gpu
CURRENT="$OUT/dual"
python3 -B "$GPU/export_zerofg.py" --gpu-dispatch "$ZEROFG" "$CURRENT"
python3 -B "$GPU/check_dispatch.py" "$CURRENT"
python3 -B ../restore_whole.py "$CURRENT" "$OUT/whole"
python3 -B test_eco.py
python3 -B eco_probe.py "$CURRENT" "$DD" "$OUT/replay" "$ANDROID_NDK_HOME"
python3 -B eco_report.py "$SAVED_RESULTS" | cmp - eco-device.json
```

Rebuilt probes report both hashes and check every byte of each
stripped program after accounting for the linker build ID. The
[corrected Android linkage check](../../visible/turn/PLANNER.md) used
two distinct source archives. It preserved the 1,472 dynamic names and
types on `5e3228a` and the 1,453 on `cc7a51d`. Software replay included explicit Compat, the
two measured identities, earlier versions and unknown devices at
both heights and all three factors. These are selection and image
checks on llvmpipe. They do not measure gameplay delivery.

## Paired phone test

For each height and driver, alternate the earlier and combined
executables under disabled, empty and restored cache conditions.
Include independent cache seeds and a final migration from the
old program's saved file. Match each group to the original driver
receipt. Check both private files before and after each launch.
Compare setup plus the first ×2 and ×4 recordings, warm recording
time and complete GPU time separately. The startup packet does not
include screen presentation or an app launch.

## A740 replay, 28 December 2026

[All 84 processes](eco-device.json) matched the eight earlier group
checksums for their driver and height, covering 1,344 generated images.
The same comparison ran before
this one, but its idle guard closed early. Those 62 launches are
excluded from the measurements below. The complete repeat used fresh
files throughout.

The first three columns of timings are paired median differences in
milliseconds for setup plus the first ×2 and ×4 CPU recordings.
A negative result is faster. The fourth timing column is the actual
time on the first launch reading an integer-center file. All 36
matched startup observations improved.

| Driver | Height | Off | Empty | Restored | Prior file |
|---|---:|---:|---:|---:|---:|
| System | 720 | −26.59 | −28.23 | −0.530 | 16.580 |
| System | 1080 | −26.76 | −30.91 | −0.230 | 17.326 |
| Turnip | 720 | −63.70 | −59.80 | −0.234 | 10.077 |
| Turnip | 1080 | −58.56 | −57.24 | −0.062 | 10.504 |

Fresh driver files fell from 252,993 to 231,794 bytes on System and
from 175,533 to 146,909 bytes on Turnip. Opening a prior file added
the new camera module and grew that file to 260,739 and 182,645 bytes
respectively. No process touched the other driver's file. Users with
an old file should expect a one-time compile. The normal restored
timings above use the new program's own file.

Warm timings below are paired medians in microseconds. Each launch
contributes one observation per factor, averaging two cycles. The
two slower CPU cells are at 720p ×2. All twelve GPU cells improved.
The recording and GPU columns measure overlapping parts of the work
and must not be added to estimate presentation latency.

| Driver | Height | CPU ×2 | CPU ×3 | CPU ×4 | GPU ×2 | GPU ×3 | GPU ×4 |
|---|---:|---:|---:|---:|---:|---:|---:|
| System | 720 | +0.026 | −1.563 | −3.073 | −32.76 | −27.27 | −32.08 |
| System | 1080 | −1.329 | −1.094 | −0.912 | −28.02 | −25.23 | −28.41 |
| Turnip | 720 | +0.312 | −0.886 | −1.120 | −27.11 | −30.73 | −23.80 |
| Turnip | 1080 | −0.964 | −1.146 | −0.937 | −18.36 | −18.18 | −21.62 |
