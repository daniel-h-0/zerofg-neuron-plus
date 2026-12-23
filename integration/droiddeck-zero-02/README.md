# DroidDeck Zero 02 (archive)

> **The source of the Zero 02 app of December 2026, not the current one.** That is in [droiddeck-dev](../droiddeck-dev/README.md). The folder was called `integration/droiddeck`, as it still is at the tag [`dd-zero-02`](https://github.com/daniel-h-0/zerofg-neuron-plus/tree/dd-zero-02/integration/droiddeck). Its two quantized networks have moved to [droiddeck-dev/htp_models](../droiddeck-dev/htp_models), because the current build uses them. To rebuild Zero 02, take the tag.

**[Download the private APK](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-02)** · [Phone instructions](TESTING.md) · [Pathogenic](measurements/PATHOGENIC.md) · [Skyrim](measurements/QUEUE.md)

Install the single arm64 APK and open **Zero Lab → Status**. Run **Test both NPU workers** if enabled. **Copy test report** provides a short summary for a reply. This step requires no root, computer, Steam account or game. The second icon opens the full DroidDeck Zero launcher. The app uses its own library.

For a first visual comparison use **All off** versus **Lite + GPU**. Try **Paired 60** only after the test passes. Stock firmware may restrict FastRPC. The app never tries to enable it. Record both driver versions and the game. A stable 60 FPS input at 720p is a useful test case.

## What to inspect

| Question | Entry point |
|---|---|
| Which worker is selected and what does the report copy? | [Phone.kt](ui/Phone.kt), [controls](ui/ZeroPanel.kt) and [settings](ui/ZeroLab.kt) |
| Which draws get jitter, and how is the queue paced? | [Game layer](layer/jitter_trial_layer.c), [position patcher](layer/spirv_jitter.h) and [shared record](layer/jitter_shm.h) |
| How does reconstruction handle motion and the HUD? | [Resolve](shaders/jitter_sr.frag), [motion](shaders/jitter_motion.frag), [camera](shaders/jitter_cam.frag) |
| Where does a late correction go? | [Vulkan hook](compositor/jitter_sr_hook.h), [HTP queue](compositor/jitter_npu_grid.h) and [spatial worker](workers/zsr_npud.cpp) |
| How does the generator fit? | [DroidDeck bridge](compositor.patch), [Neuron+ backend](compositor/framegen_neuron.cpp) and [app UID transport](compositor/zero_child.h) |
| How do HTP and HVX share the DSP? | [Per-pair VTCM changes](neuron.patch), [paired probe](compositor/zero_check.cpp) and [measurements](measurements/PAIR.md) |

At real input C, the paired path queues C's spatial correction while resolving B. A completed correction can only apply to its own ticket. The generator uses reconstructed A and B for the midpoint. The extra source interval is part of that tradeoff. Repeated images do not advance history. A missed NPU generation gets no replacement GPU midpoint.

The GPU preset runs Grid Lite with ZeroFG ReallyZero. The paired preset uses the same final resolve with an HTP luma residual, then mode 70 on HVX. The temporal resolve here reads injected sample positions. For unjittered video use the [ZeroSR comparison tools](https://github.com/daniel-h-0/ZeroSR/tree/main/tools).

## What has run

- The earlier v73 phone test completed both workers in DroidDeck on AYN Thor. The instrumented game build reached 119.63–119.87 presentations/s in two short Pathogenic camera tests. Two earlier attempts exited unexpectedly. [Timings and methods](measurements/PATHOGENIC.md) · [Turnip replay](measurements/TURNIP.md).
- Zero 02 adds SM8850 support. Qualcomm QAIRT 2.52 identified both HTP contexts as v81, SoC 87. The 720p and 1080p HVX libraries target v81. Matching Android RPC stubs, an offline routing test and a clean frontend rebuild passed. No physical SM8850 result yet. A reported GPU model alone never selects an NPU binary.
- The most useful first reply is the chip, test result and driver versions. For artifacts, compare a fixed HUD and a moving edge with FG off, GPU FG, then NPU FG if supported. A short crop is enough.

## Rebuild the frontend

Use Linux, JDK 17, Python 3, Android SDK 34, build tools 35.0.0 and an Android Gradle cache or network access. The repository can be anywhere. Provide a clone containing [DroidDeck c83d4bc](https://github.com/Droid-Deck/DroidDeck/tree/c83d4bcec255bae98a2754b84294507ee485f8cd), the unmodified release asset and a new output directory.

```sh
export DD_REPO=/path/to/DroidDeck
export APK=/path/to/DroidDeck-Zero-02-arm64.apk
export OUT=/path/to/new-build
bash integration/droiddeck-zero-02/rebuild.sh
```

The script checks the APK hash, exports the pinned tree, applies [the app changes](android.patch) and copies the three Kotlin sources from [ui](ui). It reuses the signed test package's runtime assets and native files. Sign your result with your own Android test key. A differently signed package cannot update Zero 02. Use a separate test device or a fresh test installation. Leave normal DroidDeck installed. No signing keys are included.

## Local checks

From the integration directory on Linux, run the following commands. The first test simulates 13 exchanges with the ZeroSR worker, including truncated buffers and failed requests. The second checks frame identity and queue acknowledgements. The last one exercises eight phone configurations using the Kotlin compiler cache from the frontend build.

```sh
work=$(mktemp -d)
g++ -std=c++17 measurements/protocol_test.cpp -o "$work/protocol" && "$work/protocol"
g++ -std=c++17 measurements/sequence_test.cpp -o "$work/sequence" && "$work/sequence"
bash workers/test_phone.sh
```

The archived [Turnip replay](measurements/turnip_replay.c) includes the pinned DD compositor's `effects_chain.c`. The Android [pair probe](measurements/pair_probe.cpp) uses the include path `-Icompositor`. The measurements are from the earlier v73 experiments. The phone check uses [zero_check.cpp](compositor/zero_check.cpp).

## Native integration

The changes here are opt-in. The rest of this repo still builds the independent generator.

1. Apply [neuron.patch](neuron.patch) to the Neuron+ repository at `8b501d32018b7276cfa6cc3c0582810195f20611` in a clean export. This adds the per-pair cache policy to the client, owner, worker and flag definitions. Rebuild them together. [Inline build](../../BUILD.md).
2. Apply [compositor.patch](compositor.patch) to the pinned DD export. Copy [compositor](compositor) files into `app/src/main/cpp/waylandcomp/src` along with the matching `libzfn.a`. Build the droiddeckwayland CMake target using NDK 28.2.13676358, arm64 Android API 26, shared libc++, and [ZeroFG 1e4b887](https://github.com/ZeroFGLabs/ZeroFG/tree/1e4b887c535d68d94051a9603026d04f60994e0b). The packaged helpers target API 33. Build zero_check.cpp as a separate executable linked against the inline library. The source headers contain the compiled SPIR-V. The [GLSL](shaders) is provided for review.
3. [compile.sh](workers/compile.sh) rebuilds the v81 skeletons and contexts. Set NEURON to the patched repository, KIT to the absolute workers directory, MODEL to its selftest_model.cpp, SDK to QAIRT 2.52.0.261104, HEX to Hexagon SDK 6.4.0.2, CXX to clang++-18 and OUT to an empty directory. The host needs libc++, libc++abi and libunwind. Compare the generated graph names, shapes, quantization, target and stub against the shipped build before changing any hashes.
4. The two [quantized plans](../droiddeck-dev/htp_models) include model notices. [test_phone.sh](workers/test_phone.sh) exercises phone routing with the cached Kotlin 2.1.0 compiler. Native changes require repackaging and updating the asset hashes in ZeroLab.kt. The short rebuild intentionally reuses the shipped native code.

The Zero 02 build is for private review only. The project's own source in this folder is licensed as [LICENSE.md](../../LICENSE.md) scopes it, which leaves out the weights and the lines quoted from DroidDeck. DroidDeck is GPLv3. Its license, Qualcomm notices and model attribution are in the APK under `assets/zero`. The SDKs and signing keys are excluded.
