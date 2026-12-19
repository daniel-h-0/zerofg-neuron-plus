# Building the development client, owners and workers

This builds the Neuron+ inline client library, the two owners and the HVX workers from this folder's
development source. It was run on 19 December 2026 on Ubuntu 24.04 x86-64 (WSL), from a clean export of
this repository. Nothing below was run on a device.

## What you need

| Tool | Version used | Used for |
| --- | --- | --- |
| Android NDK, Linux host | 30.0.16248370 (clang 21.0.0) | client, owners |
| Hexagon SDK, Linux | 6.4.0.2, Hexagon tools 19.0.04 | `qaic`, QuRT headers, `libcdsprpc.so` to link against, DSP compiler |
| Bash, Git | 5.2, 2.43 | the scripts and the patches |

Set both paths as absolute Linux paths:

```sh
export ANDROID_NDK_HOME=/path/to/ndk/30.0.16248370
export HEXAGON_SDK_ROOT=/path/to/Hexagon_SDK/6.4.0.2    # holds incs, ipc, rtos and tools
```

No QAIRT, model, ZeroFG checkout or device is needed for these targets.

## Commands

From the root of a fresh clone:

```sh
git apply integration/droiddeck/neuron.patch
git apply integration/droiddeck-dev/engine-since-zero-02.patch
cp -r integration/droiddeck-dev/thor-npu/zerofg/bench/. bench/

bash bench/resident/present/link/build_inline_checks.sh build/inline
bash integration/droiddeck-dev/build_workers.sh build/workers
```

The first three lines are the recipe in [README.md](README.md). Run them once, on an unmodified tree.
`ARCHS=v81 bash integration/droiddeck-dev/build_workers.sh build/workers` builds only the v81 workers.

## What each step produces

| File | What it is |
| --- | --- |
| `build/inline/libzfn.a`, `inline.h` | The inline client, without the timing read. |
| `build/inline/timing/libzfn.a`, `inline.h`, `timing.h` | The same client with `zfn_last_timing` (`-DZFN_PAIR_TIMING`). |
| `build/inline/probe720`, `probe1080` | Android test executables linked against the timing client. |
| `build/workers/owner720`, `owner1080` | The Android owners. The same owner serves v73 and v81. |
| `build/workers/v73/720/libresident_skel.so` and `v73/1080/...` | HVX workers for v73. |
| `build/workers/v81/720/libresident_skel.so` and `v81/1080/...` | HVX workers for v81. |

Keep each owner with the worker of the same height. `build_inline_checks.sh` stops with an error if
the client imports FastRPC or a Vulkan entry point, or lacks one of its ten entry points, or if the
default client carries the timing read.

`build_workers.sh` is the build the development app uses for its owners and workers:

- The owners link [owner_stack_init.cpp](../droiddeck/workers/owner_stack_init.cpp). It raises the
  FastRPC thread stack to 128 KiB before the first call. Its comment names 1080p paths that need more than
  the 16 KiB default. `bench/resident/build.sh` does not link it, so do not use the owner from that script
  with this source.
- The v81 workers use the same compile lines as the v81 loop in
  [phone/compile.sh](thor-npu/ideas/jitter_trial/suite/droiddeck/phone/compile.sh), without the QAIRT
  and model steps.

## What was checked on the host

- Every output has the expected ELF type. The client and owners are AArch64. The workers are Hexagon shared
  objects with ELF flags `0x73` or `0x81`, and soname `libresident_skel.so`.
- The functions declared in `inline.h` (ten) and `timing.h` (one) match the archives' exported functions in
  both directions. The default archive does not export `zfn_last_timing`. The timing archive does.
- The client archives import libc, `AHardwareBuffer` functions and libc++ (`std::__ndk1`), and no FastRPC
  symbol. A compositor that links them needs a compatible libc++.
- The owners need `libandroid.so`, `liblog.so`, `libcdsprpc.so` and libc. They contain the stack setting.
- Built from the development workspace's own tree with the same commands, both client archives are byte
  for byte the same. The worker's preprocessed source (720p, v73) is the same. The DSP compiler does not produce
  byte-identical worker objects even from one tree twice, so worker binaries are compared by source, not
  by hash.

## Differences from the development app's binaries

- The app's owners and client archive were built with NDK 28.2.13676358 on Windows. These use NDK 30.
- The app's client archive is compiled with `-fvisibility=hidden -fvisibility-inlines-hidden`.
  `build_inline.sh` does not use these flags. The DroidDeck compositor links the archive with
  `-Wl,--exclude-libs,libzfn.a`, which keeps its symbols out of the compositor's exports.
- Not built here: the ZeroSR HTP contexts and the QNN libraries (need QAIRT 2.52 and the models), the
  `neuron_npud` launcher, the game layer, the compositor and the APK.

## Not tested

- Nothing here has run on a device. Everything on v81 is cross-compiled only. The v73 binaries from this
  build have not run on the Thor either.
- Whether a worker loads and runs on any device.
