# Building the development client, owners and workers

This builds the Neuron+ inline client library (with and without the timing read), the two owners and the
HVX workers for v81 and v73 from this folder's development source. It was run on 19 December 2026 on
Ubuntu 24.04 x86-64 (WSL), from a fresh clone of this repository. **Nothing below has run on a device of ours. The
v81 binaries are built, never run by us.** The lab built the v81 set from this page at `3a3644c` and
ran it on an SM8850 on 19 December (section 7 of its notes). It used the Hexagon SDK 6.4.0.1 for Windows
and NDK 30.0.16248370; by its account only the tool names differ.

## What you need

| Tool | Version used | Used for |
| --- | --- | --- |
| Android NDK, Linux host | 30.0.16248370 (clang 21.0.0) | client, owners, probes |
| Hexagon SDK, Linux | 6.4.0.2, Hexagon tools 19.0.04 | `qaic`, QuRT headers, `libcdsprpc.so` to link against, DSP compiler |
| Bash, Git | 5.2, 2.43 | the scripts and the patches |
| Python 3, tar | Python 3.10 or newer, GNU tar | prepare the pinned source tree |

Set both paths as absolute Linux paths:

```sh
export ANDROID_NDK_HOME=/path/to/ndk/30.0.16248370
export HEXAGON_SDK_ROOT=/path/to/Hexagon_SDK/6.4.0.2    # holds incs, ipc, rtos and tools
```

The script normally uses the compiler directory under `HEXAGON_SDK_ROOT/tools/HEXAGON_Tools`.
If your SDK has multiple tool versions or its compiler symlinks live separately, set
`HEXAGON_BIN` to the absolute directory containing `hexagon-clang`, `hexagon-clang++` and
the matching linker. The build puts that directory first on its own PATH.
The SDK root still supplies the headers, interface compiler and runtime libraries.

No QAIRT, model, ZeroFG checkout or device is needed for these targets.

## Commands

From a clone containing the [recorded engine base](README.md#applying-the-engine-patch),
choose a new output directory with an existing parent.

```sh
python3 integration/droiddeck-dev/prepare_engine.py ../neuron-dev
# Optional regression check for the source preparation step
# python3 -B integration/droiddeck-dev/test_prepare_engine.py
cd ../neuron-dev

bash bench/resident/present/link/build_inline_checks.sh build/inline
ARCHS=v81 bash integration/droiddeck-dev/build_workers.sh build/workers
```

Run the build commands inside the prepared tree. `build_workers.sh` checks for the mode 70 base
and all three overlay steps.
Without `ARCHS`, `build_workers.sh` builds the v73 and the v81 workers (about four minutes here).
Both settings build the two owners.

## What differs for v81

Only the DSP side. `build_workers.sh` compiles and links the worker with `-mv81` and the SDK's
`rtos/qurt/computev81/include` headers in place of `-mv73` and `computev73`. Every other flag, the
`qaic` stubs, the RPC helpers in `rpc/` and the Hexagon tools (19.0.04) are the same for both. The output
ELF flags are `0x81` (v81) and `0x73` (v73). The owner and the client are Android code and are the same for
both chips. These compile lines match the v81 loop of
[phone/compile.sh](thor-npu/ideas/jitter_trial/suite/droiddeck/phone/compile.sh), which also builds the
ZeroSR contexts and so needs QAIRT. `bench/resident/build.sh` builds v73 only.

## Outputs

| File | What it is |
| --- | --- |
| `build/workers/v81/720/libresident_skel.so`, `v81/1080/...` | HVX workers for v81 |
| `build/workers/v73/720/libresident_skel.so`, `v73/1080/...` | HVX workers for v73 (without `ARCHS`) |
| `build/workers/owner720`, `owner1080` | Android owners, one per height, for either chip |
| `build/inline/timing/libzfn.a`, `inline.h`, `timing.h` | Client with `zfn_last_timing` (`-DZFN_PAIR_TIMING`) |
| `build/inline/libzfn.a`, `inline.h` | Client without the timing read |
| `build/inline/probe720`, `probe1080` | Android test programs linked against the timing client |

Each worker file is named `libresident_skel.so`. Keep each owner with the worker of the same height.

## Placing the files

Nothing is installed by these scripts, and the client reads no files. What the code expects:

- The host creates a connected `SOCK_SEQPACKET` socket pair, starts the owner with one end's descriptor
  number as its only argument, and passes the other end to `zfn_open...`.
  [launch.hpp](../../bench/resident/present/link/launch.hpp) does this for the probes: it starts the owner
  with `posix_spawn` and the caller's environment.
- The owner asks the cDSP for an unsigned module and opens `resident` on `_dom=cdsp`
  ([owner.cpp](../../bench/resident/present/link/owner.cpp), lines 27 to 31). The FastRPC loader finds
  `libresident_skel.so` through `ADSP_LIBRARY_PATH`. So set `ADSP_LIBRARY_PATH` to the folder that holds the
  worker of the owner's height, followed by the device's own DSP folders. The development app does this
  in [zero_child.h](thor-npu/ideas/jitter_trial/suite/droiddeck/zero_child.h) (line 37): its own
  `workers/720` or `workers/1080` folder, then `/vendor/dsp/cdsp;/vendor/lib/rfsa/adsp;/system/lib/rfsa/adsp`.
  In the APK the owners are `lib/arm64-v8a/libzero720.so` and `libzero1080.so`, and the v81 workers are
  `assets/zero/v81/workers/720|1080/libresident_skel.so`
  ([prepare.py](thor-npu/ideas/jitter_trial/suite/droiddeck/prepare.py)).
- Whether an unprivileged process on an SM8850 phone may open an unsigned cDSP module has not been
  checked by us. The lab reports that it may: a plain `adb shell` process without root, with
  `ADSP_LIBRARY_PATH` set as above, opened both workers on a POCO F8 Ultra (section 7 of its notes).

To exercise the timing read with the probe, as [INLINE.md](../../bench/resident/present/link/INLINE.md)
describes: `probe720 OWNER FILE pair`, where `FILE` holds at least 17 consecutive, tightly packed RGBA8
1280 x 720 images. It prints one line per pair with `round_trip_ns`, `owner_ns`, `cut` and the six stage
tick counts.

## What the timing read was written for

Read in the code; not measured on v81.

- It is filled for `zfn_generate` and `zfn_generate_clocked`, and for progressive batches with one output.
  Progressive batches with more than one output give no sample.
- The probe's timing mode opens with `zfn_open_cached(..., ZFN_CACHE_PAIR)` and options
  `{width, height, mode 70, 4 workers, corner 1}` ([check_inline.cpp](../../bench/resident/present/link/check_inline.cpp),
  lines 17 and 58). Mode 70 is `latest_mode` in `bench/resident/adaptive/modes.h`.
- The development app opens with the same call, `ZFN_CACHE_PAIR` when ZeroSR runs alongside and
  `ZFN_CACHE_DEFAULT` otherwise, 4 workers by default and 1 to 4 by setting
  ([framegen_neuron.cpp](thor-npu/ideas/jitter_trial/compositor/framegen_neuron.cpp), lines 429 to 435
  and 1051 to 1082).
- The stage times come from `qurt_sysclock_get_hw_ticks()` (`rpc/tf_common.h`). INLINE.md gives 19,200
  ticks per millisecond for the current worker. That rate is the Thor's (v73); it has not been checked on v81.
  In the lab's eight runs on v81 no pair's stage sum went above `owner_ns`. That does not contradict the
  rate, and it does not prove it.

## Check shared motion search

After preparing the engine, run from the repository root with the SDK environment above. Use a new output directory.

```sh
bash integration/droiddeck-dev/check_search.sh ../neuron-dev build/pinned-search
```

This checks the shared headers against standalone, then runs its search fixture against the mode 70 pipeline in a temporary copy. The v73 and v81 simulators must reproduce the scalar winners at 720p and 1080p, including all-tie patches and border rows. The test keeps device and game timing separate. Both workers use an unrounded average of the two matching costs before packing the displacement key.

The camera proposals share 20 KiB in each worker state. Each pass waits for the pool before reusing that space. This moves the large Compass and Meridian objects off the FastRPC dispatch stack. Keep the integration's 128 KiB request for the rest of the call chain.

## What was checked on the host

- Every output has the expected ELF type: AArch64 for the client, probes and owners; Hexagon shared objects
  with ELF flags `0x81` or `0x73` and soname `libresident_skel.so` for the workers.
- The functions declared in `inline.h` (ten) and `timing.h` (one) match the archives' exported functions in
  both directions. The default archive does not export `zfn_last_timing`. The timing archive does.
- The client archives import libc, `AHardwareBuffer` functions and libc++ (`std::__ndk1`), and no FastRPC
  symbol. A program that links them needs a compatible libc++.
- The owners need `libandroid.so`, `liblog.so`, `libcdsprpc.so` and libc, and they link
  [owner_stack_init.cpp](../droiddeck/workers/owner_stack_init.cpp), which raises the FastRPC thread stack to
  128 KiB before the first call. Its comment names 1080p paths that need more than the 16 KiB default.
  The owner from `bench/resident/build.sh` leaves it out, so do not use that owner with this source.
- Built from the development workspace's own tree with the same commands, both client archives are byte
  for byte the same. The worker's preprocessed source (720p, v73) is the same. The DSP compiler does not
  produce byte-identical worker objects even from one tree twice, so workers are compared by source, not
  by hash.
- Each worker carries the Hexagon linker's command line, which includes the absolute paths of your build
  folder and SDK. Keep that in mind before sharing a worker.

## Differences from the development app's binaries

- `build_workers.sh` follows steps 1 and 2 of
  [build_neuron_fg.ps1](thor-npu/ideas/jitter_trial/neuron_fg/build_neuron_fg.ps1), the workspace's
  Windows build, which defaults to NDK 28.2.13676358 for the owners and client. These use NDK 30.
- That script compiles the client with `-fvisibility=hidden -fvisibility-inlines-hidden`.
  `build_inline.sh` does not. The DroidDeck compositor links the archive with
  `-Wl,--exclude-libs,libzfn.a`, which keeps its symbols out of the compositor's exports.
- Not built here: the ZeroSR HTP contexts and the QNN libraries (need QAIRT 2.52 and the models), the
  `neuron_npud` launcher, the game layer, the compositor and the APK.

## Not tested

- Nothing here has run on a device of ours. Everything on v81 is built, never run by us; the lab's run is
  in section 7 of its notes. The v73 binaries from this build have not run on the Thor either.

## Cross-repository checks

Run from the Neuron+ repository root on Linux. Set `DD` to a clean DroidDeck
checkout at `8283f43`, `PATCHED_DD` to the disposable native tree prepared
using this export, and `SR` to a [ZeroSR checkout](https://github.com/daniel-h-0/ZeroSR)
(use `080806b` or later for the visibility check). Use absolute paths. The host needs the Vulkan headers,
Mesa lavapipe, Khronos validation layers, NumPy and the C/C++ toolchain.
Set `FIT_VK_VALIDATION` to a local validation-layer prefix if needed.

```bash
dev=integration/droiddeck-dev
j="$dev/thor-npu/ideas/jitter_trial"
out=$(mktemp -d)
python3 -B "$dev/test_prepare_engine.py"
python3 -B "$dev/prepare_engine.py" "$out/engine"
export ZERO_NEURON_LINK_DIR="$out/engine/bench/resident/present/link"
bash "$j/native_tests/droiddeck_routes.sh" "$DD"
bash "$j/suite/fit_host_checks.sh"
python3 -B "$j/suite/host_chain.py" "$PATCHED_DD" --continuous --direct-r8 --zerosr "$SR"
```

The last check rejects different trained weights before rendering. It also
compares both projected weight blocks and the reconstructed pictures.

## Shared motion bench

The optional mode 70 experiment publishes motion and the cut decision for
a real pair before drawing generated pictures. Only the 720p path supports
publication. The 1080p worker must refuse the request and leave its buffer
untouched. Neither test requires changing the phone or installing an APK.

Use the same paths as above. The temporary tree has a symbolic link to
ZeroSR and its own patched copy of the worker. Do not use it for packaging.
The include path points the ZeroSR adapter at that same engine.

```bash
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

With ZeroSR at `a47fdb4` or later, the same publisher can also exercise
five additional silhouettes and six color sequences. The command
checks exposed pixels against independent Lines 4 and covered pixels
against spatial on each clip. Omit `--color` for the five grayscale cases.

```bash
python3 -I "$SR/vulkan/check_visibility.py" "$out/pub/new/test" \
    "$SR/build/zsr" "$SR/build/shaders" --check --color
```

The host matrix compares the original, unarmed and armed workers. All 30
720p cases and 11 unsupported 1080p cases kept identical pictures. This
does not measure FastRPC latency, actual overlap or image quality in games.

The visibility check requires shared motion to beat spatial reconstruction
on both sides of the moving sign and match or beat independent motion on
newly exposed pixels. It uses the 1080p mask only for scoring. The older
ZeroSR at `9b9975a` fails on exposed pixels. Omit `--check-visibility` to
measure older builds. The table gives RGB mean squared error on llvmpipe
in 8-bit levels squared. Lower is better.

| Profile | Newly covered | Newly exposed |
| --- | ---: | ---: |
| Lines 4 | 235.53 | 24.09 |
| Lines 4 Bridge, original | 228.63 | 30.70 |
| Lines 4 Bridge, guarded | 229.27 | 20.23 |
| Lines | 235.08 | 24.03 |
| Lines Checked, original | 234.58 | 24.07 |
| Lines Checked, guarded | 235.16 | 20.70 |

Both consumers reset history on the cut and rejected stale pairs. Keep this
path experimental. The guard gives up some of the covered-pixel improvement,
and other motion patterns can still favor independent search.

The [Thor comparison](https://github.com/daniel-h-0/ZeroSR/blob/main/vulkan/README.md#thor-shared-motion-results-20-december-2026)
used records captured from a 720p mode 70 worker. It covers the sign,
five additional clips and two controller precision variants.
The [follow-up search](https://github.com/daniel-h-0/ZeroSR/blob/main/vulkan/README.md#thor-follow-up-with-foreground-search)
beat independent Lines 4 on newly exposed pixels in all six Thor clips.
Covered pixels still favor independent motion in some scenes. These
changes are in the consumer. The worker and record format are unchanged.
