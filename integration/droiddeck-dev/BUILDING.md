# Building DroidDeck Zero 13

This source builds for DroidDeck `cc7a51d`, with the ZeroSR accumulator, as does the [Zero 13 release](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-13). [Zero 04](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-04) is for `8283f43` and has the TSR. To build that one, use tag `dd-zero-04` and its copy of this guide.

The development builder can also target the LSFG 4 branch. Set `STOCK_APK`
to the publisher APK with SHA-256
`6d94ecda58878fefec0093072427f6128aaba3cded2addd12c63342d3b005e0a`
and point `DROIDDECK` at a repository containing
`5e3228af77cc7fc44613ee531684f6df3db63348`. The digest selects the
revision for the native patch, Android sources and Lab companion together.
The resulting Lab archive ends in `5e3228a.zip`. Keep it separate from
the earlier build. The two publisher APKs share a version name.

Run the commands from the Neuron+ repository root on Linux x86-64. Use a clone containing commit `108f5eb4`. The Android integration pins mode 70. For the standalone engine, use the [separate build guide](../../BUILD.md).

- [Build the app or its native components](#complete-android-candidate)
- [Build just the Neuron+ client, owners and workers](#what-you-need)
- [Check motion search](#check-shared-motion-search) · [Test with ZeroSR](#cross-repository-checks) · [Replay shared motion](#shared-motion-bench)

## Complete Android candidate

For changes to motion or reconstruction, check the effective worker in
addition to the exported patch files. Run `(cd integration/droiddeck-dev && python3 -B -m unittest test_prepare_engine)`.
All three targets, standalone, normal and shared-motion Android, end at
mode 70, but their sources differ. The effective file hashes in EXPORT.json are
separate for each target. Preparation checks them after applying both
patches, optional motion support and copied sources. A changed header needs
its own review and a matching regression run before updating the hash.
The checks include a clipped last strip at 1080p, split custom phase
schedules and single-writer foreground bridges at both heights.

The optional [foreground trial](foreground-trial.patch) changes the worker at
build time. It checks individual foreground motions against visible endpoint
colours, preserves supported stationary features and limits repaint on a
moving background. Where the background changes, a second local motion check
can withhold an uncertain foreground overwrite or fall back to the visible
surface. If both motions round to the same pair of source pixels, the
trial checks the subpixel colours using the renderer's interpolation.
It requires close agreement and a twofold reduction in loss to break
the tie. A separate two-way check handles moving opaque slats in front of
a moving scene and rejects repeated exterior rails. The scan runs in
strips, keeps HUD masks authoritative and falls back when a dispatch
fails. It reuses interpolation weights for shared shifts and stops
evaluating a motion once its accumulated cost rules it out. Fully
covered strips can skip the background tests. Small camera turns use
a bounded inverse only within the tested ray range. Rim pixels and
large rotations keep the full solver. The evidence checks exercise
partial cover, moving rails, soft edges and both camera paths.
For the silhouette, two overlapping vector loads stay within each row.
Each strip finishes its own mask before neighboring rows are combined.
Connected horizontal runs reuse the worker's label storage. Shared
camera axes and exact integer midpoint votes reduce per-tile work.
The displacement search packs adjacent quarter-grid samples. It stops
either direction of the rigid translation vote when the remaining
samples cannot change the decision. Keeping the runs in raster order
also lets assignment count their area and preserves the sampling
interval across gaps. On the Thor, all 2,296 calls in that comparison
matched the reference phase checksums and cut decisions across both
heights and cache modes. At 1080p the number of paired-cache calls
over 16.67 ms fell from 36 to 23 of 287, all with added foreground
layers. The 720p paired median fell from 6.91 to 6.81 ms while the
90th percentile rose from 8.52 to 8.64 ms.

For short camera turns, mode 70 also checks whether a constrained
fit can replace the second center search. A general fit, bounded
vertical motion and an independent perspective classification are
prerequisites. In a separate paired-cache run at 1080p, the slowest
pair median fell from 19.66 to 16.91 ms. Calls over 16.67 ms fell
from 24 to 10 of 287. The remaining ten were all layered inputs.
At 720p the median rose from 6.80 to 6.87 ms and the 95th percentile
fell from 9.09 to 8.92 ms. Both heights retained the phase checksums
and cut decisions in all 2,296 calls across both cache modes.
These are worker times. They exclude rendering and presentation.
The `foreground_source` entry in `EXPORT.json` records the Thor
revision and input hashes for this patch. Its exporter checks all
three layouts before replacing either file. The bounded turn search uses
both `bank.h` and `compass.h`. The same patch must reproduce both headers
in normal, motion and standalone builds. To update from the preceding
inventory, use the Thor exporter's `--compass` flag once. Later exports
verify both pins automatically.
The trial retains each target's existing dispatch mode. This remains
experimental. A rare bad match
can persist, and complex 1080p fourfold sequences can exceed a 33 ms
source interval on the worker. At 1080p even twofold generation on
layered motion can exceed the 16.7 ms budget of a 60 fps source.
Keep a standard build for comparison.

```sh
dev=integration/droiddeck-dev
python3 -B "$dev/prepare_engine.py" --standalone --foreground-trial ../fg-standalone
python3 -B "$dev/prepare_engine.py" --foreground-trial ../fg-android
python3 -B "$dev/prepare_motion.py" --foreground-trial ../fg-motion "$SR"
```

The standalone recipe reads committed sources at HEAD. The other two use
the same pinned Android base as the standard builds. Each checks the
original effective sources before applying the patch and checks every
affected file against its entry in `EXPORT.json` afterwards. The staged
worker has three independent hashes. The motion recipe keeps its motion
hooks, including a separate copy of the ordinary worker for comparisons.
Use the matching flag when checking the staged tree. Run
`check.sh` inside the selected engine tree (`zerofg/` in the shared motion
bench). The staging step adds `adaptive/check_evidence` and
`adaptive/check_stencil` to both heights.
Set `SR` to the ZeroSR checkout only for the shared motion command.

The trial packs four masked quarter strips into one HVX operation where
their inputs allow it. It skips visibility work only outside the expanded
foreground and overlay regions. Check the packed samples against the
one-strip reference on both Hexagon targets with the SDK configured below.

```sh
bash "$dev/check_foreground.sh" ../fg-android
bash "$dev/check_foreground.sh" ../fg-standalone --standalone
bash "$dev/check_foreground.sh" ../fg-motion/zerofg --motion
```

[build_candidate.sh](build_candidate.sh) and [build_lab.sh](build_lab.sh) work offline with local inputs and populated caches. They do not install or publish anything. Use new output directories with existing parents.

Export these variables as absolute paths.

| Variable | Required input |
| --- | --- |
| `DROIDDECK` | Git checkout containing `cc7a51d9788b640994cb42225d4af02f3749cba1` |
| `STOCK_APK` | Matching publisher APK, SHA-256 `8b418f74bd85bd3831c2a6bc11e83336816a74431d17bf405e24d382ffab632f` |
| `ZEROFG` | Git checkout containing both [pinned commits](zerosr/app/gpu/zerofg.json) (`1e4b887` and `61f264b`). The builder applies the local RC7 compatibility patch. The second commit includes the public split-dispatch and HUD fixes. |
| `ANDROID_HOME` | SDK with API 34, Build Tools 35.0.0, `cmdline-tools/latest` and NDKs 28.2.13676358 (app and client) and 30.0.16248370 (FG owners) |
| `HEXAGON_SDK_ROOT` | Hexagon SDK 6.4.0.2 with Tools 19.0.04, including `qaic` and QuRT headers for v73 and v81 |
| `QAIRT_ROOT` | QAIRT 2.52.0.261104 with matching host, Android, v73 and v81 libraries |
| `KEY_STORE`, `KEY_PASSWORD_FILE` | **Signed builds only.** Existing private signer and password file outside the checkout |

Install Bash, Git with `--no-lazy-fetch`, GNU tar, Python 3.10+, a C++17 compiler, PowerShell 7, CMake and JDK 17. Signed builds need Gradle 8.10.2 and DroidDeck's dependencies in the local Gradle cache. If the Qualcomm tools need compatibility libraries, set `HEXAGON_HOST_LIBS` and `QNN_HOST_LIBS` to the corresponding directories. Keep them off the global library path.

The 5e3228a LSFG 4 build needs `net.lingala.zip4j:zip4j:2.11.5` for the app and its Lab companion. If you isolate the signing Gradle home, make the populated dependency cache available to both offline builds with `GRADLE_RO_DEP_CACHE` pointing to the directory containing `modules-2`. The signing home keeps its own writable cache.

### Coast native check

For [Kestrel](zerosr/measurements/KESTREL.md), build Lark and its
pair first. The new motion pass reads camera exposures from the same
ring. Kestrel changes the descriptor layout and the phase row. Keep
the five shader modules and the matching header together. The trial
rejects signed builds.

For [Wren](zerosr/measurements/WREN.md), build Finch first. Direction
isolates the quad change. Wren adds the learned projection and phase
recovery. Smooth isolates the low-range display correction.
[Lark](zerosr/measurements/LARK.md) combines local detail gain, stronger
low-range filtering and a revised phase decision. All four are
native-only. Use the same reference and check each adjacent pair.

For [Finch](zerosr/measurements/FINCH.md), keep Cove as the control.
The learned correction runs on the compositor for both reconstruction
routes. The native trial stays separate from signed builds.

For [Cove](zerosr/measurements/COVE.md), compare the new native
build with Reef. Both use the original worker payloads in their matched
pairs. Keep the same reference for the full comparison. The extra
reconstruction stage is opt-in and excludes signing.

For [Reef and Brake](zerosr/measurements/REEF.md), start from
Wake and use the same reference throughout. Each reconstruction
option builds a separate native trial. The two new options exclude
signing and leave the standard build unchanged.

For [Wake](zerosr/measurements/WAKE.md), keep Surf and the same
reference as controls. The native trials require the complete export,
including the measurement records. The shipping build is unchanged.

For [Surf](zerosr/measurements/SURF.md), keep Swell and the same
reference as controls. The native trials require the complete export,
including the measurement records. The shipping build is unchanged.

For [Swell](zerosr/measurements/SWELL.md), use the reference and
Tide as the control. All three builds must use the same DroidDeck,
ZeroFG and NDK revisions. The Swell comparison needs the scored JSON
and its digest from this export. Use a full checkout for the check.

For [Tide](zerosr/measurements/TIDE.md), retain the Coast Recovery build
and its matched files as the control. The steps below check three
independent builds against the same reference. All reconstruction
switches require native builds. The standard and signed builds retain
their existing shaders.

[Coast](zerosr/measurements/COAST.md) is an opt-in temporal reconstruction
trial for the continuous GPU and on-time NPU knot paths. Use the build
inputs above plus NumPy, a host C compiler and the Vulkan development
headers and loader. Use matching publisher revisions for both builds.
The two commands below create isolated trees. They do not sign, install
or alter a profile. Keep the stock and candidate outputs for comparison.

```sh
dev=integration/droiddeck-dev
bash "$dev/build_candidate.sh" --native ../reference
bash "$dev/build_candidate.sh" --coast-recovery --native ../coast
python3 "$dev/zerosr/temporal_bench/coast_preflight.py" ../reference ../coast ../coast-check.json --pair ../coast-pair
python3 "$dev/zerosr/temporal_bench/coast_preflight.py" ../reference ../coast ../coast-check.json --verify-pair ../coast-pair
```

Add the Tide arm to that reference and compare it directly to the
control. Use fresh directories. Both pair folders retain the historical
subdirectory name `coast` for the trial binaries. Read the `trial` field
in each receipt to identify the arm.

```sh
bench="$dev/zerosr/temporal_bench"
bash "$dev/build_candidate.sh" --tide-trial --native ../tide
python3 "$bench/coast_preflight.py" ../reference ../tide ../tide-check.json --pair ../tide-pair
python3 "$bench/coast_preflight.py" ../reference ../tide ../tide-check.json --verify-pair ../tide-pair
python3 "$bench/tide_preflight.py" ../reference ../coast ../tide ../coast-pair ../tide-pair
```

The last check verifies both linked replays, exactly the phase and
quad header changes between trials, identical reference and shared
payloads and two changed trial libraries. To reproduce the older
combined Coast experiment separately use `--coast-trial`. Its receipt
says `coast`. The matched control says `coast-recovery` and the new
native trial says `tide`.

To compare Swell with Tide, keep the `reference`, `tide` and
`tide-pair` directories above. From the repository root, run

```sh
dev=integration/droiddeck-dev
bench="$dev/zerosr/temporal_bench"
bash "$dev/build_candidate.sh" --swell-trial --native ../swell
python3 "$bench/coast_preflight.py" ../reference ../swell ../swell-check.json --pair ../swell-pair
python3 "$bench/coast_preflight.py" ../reference ../swell ../swell-check.json --verify-pair ../swell-pair
python3 "$bench/tide_preflight.py" --swell ../reference ../tide ../swell ../tide-pair ../swell-pair
python3 "$bench/swell_results.py"
python3 -m unittest discover -s "$bench" -p 'test_swell*.py'
```

The comparison checks both native replays against the scored executables,
checks all four Swell shader digests against the measurements, and refuses
a changed reference, worker or probe protocol. The final two commands
check the motion and recovery records with Python 3.11+ and NumPy. Keep
the native comparison separate from any decision to sign or ship.

To compare Surf with Swell, retain the same `reference`, `swell` and
`swell-pair` directories. Use fresh output paths for Surf.

```sh
dev=integration/droiddeck-dev
bench="$dev/zerosr/temporal_bench"
bash "$dev/build_candidate.sh" --surf-trial --native ../surf
python3 "$bench/coast_preflight.py" ../reference ../surf ../surf-check.json --pair ../surf-pair
python3 "$bench/coast_preflight.py" ../reference ../surf ../surf-check.json --verify-pair ../surf-pair
python3 "$bench/tide_preflight.py" --surf ../reference ../swell ../surf ../swell-pair ../surf-pair
python3 "$bench/surf_results.py"
python3 -m unittest discover -s "$bench" -p 'test_surf*.py'
```

The check binds both replay executables and all four Surf shaders to
the measurement record. It requires the same worker payloads in both
pairs and only the phase and quad headers to differ. The build rejects
`--signed` for this experiment.

To compare Wake with Surf, retain the same `reference`, `surf` and
`surf-pair` directories. Use fresh output paths for Wake.

```sh
dev=integration/droiddeck-dev
bench="$dev/zerosr/temporal_bench"
bash "$dev/build_candidate.sh" --wake-trial --native ../wake
python3 "$bench/coast_preflight.py" ../reference ../wake ../wake-check.json --pair ../wake-pair
python3 "$bench/coast_preflight.py" ../reference ../wake ../wake-check.json --verify-pair ../wake-pair
python3 "$bench/tide_preflight.py" --wake ../reference ../surf ../wake ../surf-pair ../wake-pair
python3 "$bench/wake_results.py"
python3 -m unittest discover -s "$bench" -p 'test_wake*.py'
```

The check revalidates the Surf and Wake measurements. It binds
both replay executables and all four Wake shaders to
the measurement record. It requires the same worker payloads in both
pairs and only the phase and quad headers to differ. The build rejects
`--signed` for this experiment.

For Brake and Reef, retain the reference and Wake pair from the
preceding commands. Choose fresh paths for the other outputs.

```sh
dev=integration/droiddeck-dev
bench="$dev/zerosr/temporal_bench"
for name in brake reef; do
    bash "$dev/build_candidate.sh" "--$name-trial" --native "../$name"
    python3 "$bench/coast_preflight.py" ../reference "../$name" "../$name-check.json" --pair "../$name-pair"
    python3 "$bench/coast_preflight.py" ../reference "../$name" "../$name-check.json" --verify-pair "../$name-pair"
done
python3 "$bench/tide_preflight.py" --brake ../reference ../wake ../brake ../wake-pair ../brake-pair
python3 "$bench/tide_preflight.py" --reef ../reference ../brake ../reef ../brake-pair ../reef-pair
python3 "$bench/reef_results.py"
python3 -m unittest discover -s "$bench" -p 'test_reef*.py'
```

The first comparison permits only a new vertex shader. The second
also requires a changed phase shader. Both verify the measurement
records, replay executables, linked shaders and paired payloads. Taper
is a separate host diagnostic described in the Reef report.

For Cove, keep the reference and Reef pair from the preceding commands.
Use a fresh output directory. The last check allows changes to just the
phase and quad headers and verifies the matching scores and payloads.

```sh
dev=integration/droiddeck-dev
bench="$dev/zerosr/temporal_bench"
bash "$dev/build_candidate.sh" --cove-trial --native ../cove
python3 "$bench/coast_preflight.py" ../reference ../cove ../cove-check.json --pair ../cove-pair
python3 "$bench/coast_preflight.py" ../reference ../cove ../cove-check.json --verify-pair ../cove-pair
python3 "$bench/tide_preflight.py" --cove ../reference ../reef ../cove ../reef-pair ../cove-pair
python3 "$bench/cove_results.py"
python3 -m unittest discover -s "$bench" -p 'test_cove*.py'
```

For Finch, use the reference and Cove pair from the preceding commands.
Use a new output directory. The verifier expects the phase, quad and
both arbitrary-ratio fragment modules to change. It checks the embedded
shaders and replay against the scored build and compares shared payloads.

```sh
dev=integration/droiddeck-dev
bench="$dev/zerosr/temporal_bench"
bash "$dev/build_candidate.sh" --finch-trial --native ../finch
python3 "$bench/coast_preflight.py" ../reference ../finch ../finch-check.json --pair ../finch-pair
python3 "$bench/coast_preflight.py" ../reference ../finch ../finch-check.json --verify-pair ../finch-pair
python3 "$bench/tide_preflight.py" --finch ../reference ../cove ../finch ../cove-pair ../finch-pair
python3 "$bench/finch_results.py"
python3 -m unittest discover -s "$bench" -p 'test_finch*.py'
```

Continue from the Finch pair for the Wren trials. The full source
export includes the replay code and measurements. Run from the repository
root with the same pinned inputs and new output directories.

```sh
set -e
dev=integration/droiddeck-dev
bench="$dev/zerosr/temporal_bench"
previous=finch
for trial in direction wren smooth lark; do
    bash "$dev/build_candidate.sh" "--$trial-trial" --native "../$trial"
    python3 "$bench/coast_preflight.py" ../reference "../$trial" "../$trial-check.json" --pair "../$trial-pair"
    python3 "$bench/coast_preflight.py" ../reference "../$trial" "../$trial-check.json" --verify-pair "../$trial-pair"
    python3 "$bench/tide_preflight.py" "--$trial" ../reference "../$previous" "../$trial" "../$previous-pair" "../$trial-pair"
    previous=$trial
done
python3 "$bench/wren_results.py"
python3 -m unittest discover -s "$bench" -p 'test_wren*.py'
python3 "$bench/lark_results.py"
python3 -m unittest discover -s "$bench" -p 'test_lark*.py'
```

For Kestrel, continue in the same checkout after the Lark steps.

```sh
set -e
dev=integration/droiddeck-dev
bench="$dev/zerosr/temporal_bench"
bash "$dev/build_candidate.sh" --kestrel-trial --native ../kestrel
python3 "$bench/coast_preflight.py" ../reference ../kestrel ../kestrel-check.json --pair ../kestrel-pair
python3 "$bench/coast_preflight.py" ../reference ../kestrel ../kestrel-check.json --verify-pair ../kestrel-pair
python3 "$bench/tide_preflight.py" --kestrel ../reference ../lark ../kestrel ../lark-pair ../kestrel-pair
python3 "$bench/kestrel_results.py" --quiet
python3 "$bench/kestrel_vulkan.py"
python3 -m unittest discover -s "$bench" -p 'test_kestrel*.py'
```

Use the [training and replay guide](zerosr/measurements/KESTREL.md#reproduce-the-evidence)
to check both ablations, image quality and phase recovery. Neither
ablation is a package option.

To compare [Merlin](zerosr/measurements/MERLIN.md) against Kestrel,
keep the reference and Kestrel pair above. The same phase texture serves
both. Merlin replaces four fragment shaders. Both the compiler identities
and the measured replay must match, and only the compositor and GPU probe
may differ in the comparison trees. The flags accept native builds only.

```sh
set -e
dev=integration/droiddeck-dev
bench="$dev/zerosr/temporal_bench"
bash "$dev/build_candidate.sh" --merlin-trial --native ../merlin
python3 "$bench/coast_preflight.py" ../reference ../merlin ../merlin-check.json --pair ../merlin-pair
python3 "$bench/coast_preflight.py" ../reference ../merlin ../merlin-check.json --verify-pair ../merlin-pair
python3 "$bench/merlin_preflight.py" ../reference ../kestrel ../merlin ../kestrel-pair ../merlin-pair
python3 "$bench/merlin_results.py" --quiet
python3 -m unittest discover -s "$bench" -p 'test_merlin*.py'
```

The [replay guide](zerosr/measurements/MERLIN.md#reproduce-the-evidence)
covers the display-only and clock-only controls and a fresh network fit.
The public report contains measurements and program identifiers. Keep
the built binaries, SDK and source images local.

The native trial takes its inputs from the verified export and compiles
the replay with the pinned NDK 28 shader tools. It stages four generated
shader headers for earlier trials and five for Kestrel and Merlin. Kestrel adds
the shared tally shader and widens the phase row to 13 texels.
The normal overlay, ABI, pair and GPU probe checks run on this tree.
The build fails if any pinned SPIR-V module is missing or
duplicated in the linked Android compositor. The build receipt is
`coast-native.json`. The flag rejects signed builds.

Preflight requires the generated shaders and their matching `jsr_acc.h`.
It checks five header changes for the earlier trials and six for Kestrel and Merlin.
It checks the
staged HTP contexts against their receipts for both targets, verifies
owners and packaged copies of the DSP workers, and rebuilds the scored
host executable from the trial's patched DroidDeck source. Use the same
host toolchain for a byte match. Different compilers can emit a different
executable. Preserve the output manifest for the binaries actually tested.
The Hexagon compiler can emit different code from the same worker source.
The preflight records those differences. It cannot establish DSP parity.

For a controlled comparison, use the two verified directories under
`coast-pair` with the same `shared` directory. The `reference` and `coast`
directories each contain a compositor and its matching GPU probe. All
other measured artifacts come from the reference build, including both
worker architectures. The receipt records the independent trial hashes
under `artifacts` and the matched comparison under `comparison`. Keep it
outside the new comparison directory. Verify against both retained
builds before use. Missing, stale, extra and symlinked files fail the
check. If preparation fails, use a fresh directory. The comparison
contains local native test inputs only. Keep it private and use the
existing developer runtime for dependencies.

Use a four-phase continuous or knot route to qualify the new resolve.
Plain scaling, specialist cells and the optional post-motion shader
have separate paths. The native trial shares phase resources across
paths, so include fallback, late replies, resets and mixed route tests
before signing. Rerun the phone and native checks below. Mobile timing,
power, presentation and live image quality remain open.

### Standard build

**Native checks.** Build both DSP targets, the Android owners, layer, compositor and diagnostics without signing keys.

```sh
dev=integration/droiddeck-dev
bash "$dev/build_candidate.sh" --native ../zero-native
```

For a complete trial build insert `--foreground-trial` before `--native`
or `--signed` and choose another output directory. Omitting this flag
builds the standard worker.

**Signed app.** This command includes the full native build. Keep the entire output directory for the optional Lab build. The Lab builder checks the APK against the exported frontend and the current production sources. Rebuild the app after changing those inputs.

```sh
dev=integration/droiddeck-dev
bash "$dev/build_candidate.sh" --signed ../zero-phone
(cd ../zero-phone/staging && sha256sum -c DroidDeck-Zero-13-arm64.apk.sha256)
```

The side-by-side APK is `../zero-phone/staging/DroidDeck-Zero-13-arm64.apk`. The matching Android frontend, manifest and rebuild instructions are in `../zero-phone/frontend/`. Keep the repository revision with the export for native rebuilds.

**Optional rooted overlay.** The [Zero Lab 02 installer](zerosr/app/lab/README.md) targets the same DroidDeck revision as the signed candidate and uses its existing app data. The builder checks the signed app, reuses its worker payload and builds its own compositor and diagnostic for the signed Lab runtime.

```sh
bash integration/droiddeck-dev/build_lab.sh ../zero-phone ../zero-lab
```

Keep `../zero-lab/staging/Zero-Lab-02-cc7a51d.zip` intact. The matching installer, manifest and runtime APK are also extracted into `../zero-lab/dist/`. The runtime alone has no launcher. A Lab fits one exact DroidDeck APK: after a DroidDeck update it stays off until you build and install one for the new version. A signed candidate plus Lab has taken about 19 minutes on one Linux laptop, about 8 of them for the NPU workers.

Keep the signed APK and its checksum with the measurements. Use the [frontend export](zerosr/app/frontend/frontend.md) to reuse those exact native files.

The compositor and the Neuron+ worker launchers use different Android NDKs.
The candidate script passes the launcher NDK as `ZERO_OWNER_NDK` so the
APK includes both notice sets. Set that variable for a manual phone build
when the launchers came from another NDK.

The development and standalone worker builds serialize the Hexagon link. With Tools 19.0.04 this kept the procedure linkage table in the same order in all 48 relinks of fixed objects across two builds, two resolutions and both DSP targets. Fresh compiles can still reorder vector loads. Compare the source, generated interfaces and results when rebuilding from scratch.

## What you need

The Neuron+ component build below needs Bash, Git, GNU tar, Python 3.10+, the Linux NDK and Hexagon SDK. It requires no DroidDeck, ZeroFG or ZeroSR checkout, QAIRT, signer or device.

```sh
export ANDROID_NDK_HOME=/path/to/ndk/30.0.16248370
export HEXAGON_SDK_ROOT=/path/to/Hexagon_SDK/6.4.0.2
```

Use absolute paths. If the SDK has multiple tool versions, set `HEXAGON_BIN` to the Tools 19.0.04 directory containing `hexagon-clang`, `hexagon-clang++` and the matching linker. The SDK root supplies the headers, interface compiler and runtime libraries.

## Commands

If you already [prepared the engine](README.md#applying-the-engine-patch), skip the first command. The subshell builds inside the prepared tree and leaves your shell at the repository root.

```sh
python3 -B integration/droiddeck-dev/prepare_engine.py ../neuron-dev
(
    set -e
    cd ../neuron-dev
    bash bench/resident/present/link/build_inline_checks.sh build/inline
    ARCHS=v81 bash integration/droiddeck-dev/build_workers.sh build/workers
)
```

Omit `ARCHS=v81` to build both v73 and v81, the two targets the app carries. The standalone engine also builds for [v75 and v79](../../BUILD.md#hexagon-worker). Both variants produce the same two arm64 owners. The DSP target selects `-mv73` or `-mv81` and the corresponding QuRT headers. The FastRPC interface is shared.

**Use [build_workers.sh](build_workers.sh) inside the prepared tree.** Its owners link [owner_stack_init.cpp](https://github.com/daniel-h-0/zerofg-neuron-plus/blob/dd-zero-02/integration/droiddeck/workers/owner_stack_init.cpp) to request a 128 KiB FastRPC stack before the first call. The prepared tree has its own copy from commit `108f5eb4`, so change that one. The older `bench/resident/build.sh` inside the prepared tree builds v73 only and omits that request. The one in this checkout is [the standalone build](../../BUILD.md#hexagon-worker) and does both.

## Outputs

All paths below are relative to `../neuron-dev/build/`.

| Path | Contents |
| --- | --- |
| `workers/ARCH/HEIGHT/libresident_skel.so` | Hexagon worker for v73 or v81, height 720 or 1080 |
| `workers/owner720`, `workers/owner1080` | Android owners for the matching height |
| `inline/libzfn.a`, `inline/inline.h` | Default client |
| `inline/timing/` | Client archive and headers with `zfn_last_timing` |
| `inline/probe720`, `inline/probe1080` | Android test programs linked with the timing client |

Link the client with compatible libc++ and Android hardware buffer support. Nothing links `libcdsprpc.so`. The owners [load it when they start](../../BUILD.md#how-the-owner-finds-fastrpc), and `build_workers.sh` stops if one depends on it directly. The raw DSP files contain linker command lines with absolute build paths. The [phone packager](zerosr/app/phone/build.py) strips `.comment` from the workers and checks for host paths.

## Placing the files

Keep the owner and DSP worker at the same height. The probe's `launch.hpp` in the prepared `bench/resident/present/link/` starts the owner with one inherited end of a connected Unix `SOCK_SEQPACKET` pair. The host passes the other end to the client. The owner requests an unsigned module on the cDSP.

Put the selected worker directory first in the owner's `ADSP_LIBRARY_PATH`, followed by the device's DSP directories. The [app launcher](zerosr/app/zero_child.h) does this for the app. Its `LD_LIBRARY_PATH` names only the app's own folder for the Neuron+ workers. The ZeroSR worker also gets `/system/lib64` and `/vendor/lib64`, in that order, because Qualcomm's runtime needs them. DroidDeck 0.9.2 stops unknown child processes when a session starts, so a port to it has to exempt `libzero720.so`, `libzero1080.so` and `libzerosr.so` in `OrphanReaper`. The APK contains `lib/arm64-v8a/libzero720.so` and `libzero1080.so`. The worker directories are `assets/zero/workers/HEIGHT/` for v73 and `assets/zero/v81/workers/HEIGHT/` for v81.

## Timing probe

On a configured Android target, use `probe720 OWNER FILE pair` with the matching owner and at least 17 consecutive tightly packed 1280×720 RGBA8 images. For `probe1080`, use 1920×1080. Each line reports the client round trip, owner time, cut decision and six DSP stage durations.

- The probe opens mode 70 with four workers, corner 1 and `ZFN_CACHE_PAIR`. The [app](zerosr/compositor/framegen_neuron.cpp) uses that lease alongside NPU SR and `ZFN_CACHE_DEFAULT` otherwise.
- Read `zfn_last_timing` after a successful ordinary or clocked call. Progressive batches return a sample only for a single output.
- Client and owner times are in nanoseconds. The six stage counts exclude lease acquisition and release. Thor v73 uses 19,200 hardware ticks per millisecond. The v81 rate remains unverified.

## Check shared motion search

After preparing the engine, run from the repository root with the SDK environment above and a fresh output path.

```sh
bash integration/droiddeck-dev/check_search.sh ../neuron-dev build/pinned-search
```

[check_search.sh](check_search.sh) compares nine shared headers with the standalone engine. It then runs the scalar and HVX search fixture against the mode 70 pipeline in a temporary copy. The v73 and v81 simulators must reproduce scalar winners at both sizes, including ties and borders.

## Hardware coverage

The [Thor v73 comparison](../../docs/validation.md#shared-search-and-camera-scratch) covers both FG sizes, three multipliers and two cache policies. It explains why the build keeps only the camera stack change. The [Grid Lite results](zerosr/measurements/HTP.md#continuous-grid-lite-on-thor) cover the continuous SR worker. Both are offscreen tests. In January 2027 a prototype for DroidDeck 0.9.2 [ran in games](zerosr/measurements/HARDWARE_PARETO_20270101.md#live-games-2-january) on the same device, with Turnip and with Qualcomm's own driver. Earlier v81 lab results used different workers. The current app still needs a successful paired check on SM8850.

## Cross-repository checks

Use a [ZeroSR checkout](https://github.com/daniel-h-0/ZeroSR) containing `networks/check_continuous.py`. Set `SR` to its absolute path. These tests use GCC, Clang, C++20, Vulkan headers, Mesa lavapipe, Khronos validation layers and NumPy. If the layers are outside the system path, expose them to the Vulkan loader for both tests. `FIT_VK_VALIDATION` configures only the fit script.

The example uses the native build above. Set `candidate` to `../zero-phone` for a signed build. The routing tests patch pristine source from the pinned archive. The compositor test uses the already patched build tree.

```bash
dev=integration/droiddeck-dev
j="$dev/zerosr"
candidate=../zero-native
out=$(mktemp -d)
python3 -B "$dev/test_prepare_engine.py"
mkdir "$out/stock"
tar xf "$candidate/base/pinned.tar" -C "$out/stock"
export ZERO_NEURON_LINK_DIR="$(realpath "$candidate/engine/bench/resident/present/link")"
bash "$j/tests/native/droiddeck_routes.sh" "$out/stock"
bash "$j/suite/fit_host_checks.sh"
python3 -B "$j/suite/host_chain.py" "$candidate/staging/native/dd" --continuous --direct-r8 --zerosr "$SR"
```

The last check rejects different trained weights before rendering, then compares both projected weight blocks and reconstructed pictures.

## Shared motion bench

The optional mode 70 experiment publishes motion and the cut decision for
a real pair before drawing generated pictures. Only the 720p path supports
publication. The 1080p worker must refuse the request and leave its buffer
untouched. Neither test requires changing the phone or installing an APK.

Set `SR` to the absolute path of your ZeroSR checkout. The temporary tree links to ZeroSR and has its own patched copy of the worker. Use this tree only for the experiment.

```bash
dev=integration/droiddeck-dev
out=$(mktemp -d)
python3 -B "$dev/prepare_motion.py" "$out/motion" "$SR"
fg="$out/motion/zerofg"
lab="$fg/bench/resident/adaptive/stack"
CPLUS_INCLUDE_PATH="$fg" bash "$lab/publish_test.sh" "$out/pub" "$fg/worker-baseline.cpp"
```

For both Vulkan consumers, first [build ZeroSR and its shaders](https://github.com/daniel-h-0/ZeroSR/blob/main/vulkan/README.md)
in `$SR/build`. Replay checks rotating and cut sequences and verifies rejection
of a mismatched pair. Omit `--check-only` for repeated timing passes on a GPU.

```bash
for profile in lines4 lines; do
    python3 -B "$lab/replay_publication.py" "$out/pub/new/test" \
        "$SR/build/zsr" "$SR/build/shaders" --profile "$profile" --check-only --check-visibility
done
```

Use [current ZeroSR](https://github.com/daniel-h-0/ZeroSR/blob/main/vulkan/README.md#checking-more-than-one-silhouette)
and rebuild the shaders with the executable. The moving sign above uses
a separate fixture. For generated clips, run

```bash
check_zero_visibility() {
    python3 -I "$SR/vulkan/check_visibility.py" "$out/pub/new/test" \
        "$SR/build/zsr" "$SR/build/shaders" "$@"
}
check_zero_visibility --color --stress --variants --transfer --transitions --check
check_zero_visibility --emblem --saturation --temporal --check
check_zero_visibility --sampling --detail --temporal
check_zero_visibility --hard --temporal
```

With `--check`, Bridge and Checked must beat independent Lines 4 in
RGB error on newly exposed pixels, newly covered pixels and whole moving
frames. They must also beat spatial on covered pixels. `--transitions`
adds a check on mean temporal error across seven clips. The last two commands
report Detail and 48 harder cases. The `hard-whole` rows use unrounded
sums of squared errors. Both profiles still lose on some of these clips.

See [shared motion results](https://github.com/daniel-h-0/ZeroSR/blob/main/vulkan/README.md#shared-motion-results)
for the remaining losses and the later Thor replays. The [earlier Thor replay](https://github.com/daniel-h-0/ZeroSR/blob/main/vulkan/SHARED_HISTORY.md#thor-coverage-on-fifty-clips)
used a different shader revision. Shared motion remains experimental.

The original, unarmed and armed producers gave identical pictures in all 30 cases at 720p and 11 unsupported cases at 1080p. Both consumers reset history on the cut and rejected stale pairs.

The moving-sign replay checks that shared motion beats spatial reconstruction on both sides of the sign and matches or beats its independent profile on newly exposed pixels. The 1080p mask is used only for scoring. The table shows RGB mean squared error in 8-bit levels squared on llvmpipe. Lower is better.

| Profile | Newly covered | Newly exposed |
| --- | ---: | ---: |
| Lines 4 | 235.53 | 24.09 |
| Lines 4 Bridge, original (`9b9975a`) | 228.63 | 30.70 |
| Lines 4 Bridge, first guard (`080806b`) | 229.27 | 20.23 |
| Lines 4 Bridge, diagonal coverage (`142b609`) | 223.92 | 18.67 |
| Lines | 235.08 | 24.03 |
| Lines Checked, original | 234.58 | 24.07 |
| Lines Checked, first guard | 235.16 | 20.70 |
| Lines Checked, diagonal coverage (`142b609`) | 229.63 | 19.40 |

The original Bridge fails the exposed-pixel check. Omit `--check-visibility` to measure older builds. These synthetic replays leave FastRPC latency, overlap and image quality in games open.
