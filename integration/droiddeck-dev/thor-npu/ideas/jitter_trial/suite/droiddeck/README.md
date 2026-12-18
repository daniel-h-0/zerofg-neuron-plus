# DroidDeck Zero 01 build notes

For no-root testers, use [DroidDeck Zero 02](phone/README.md). The phone
edition retains the separate package and adds an SM8850 / v81 path with
explicit worker selection and a copyable diagnostic summary.

To keep an existing Steam library, see [Zero Lab for regular DroidDeck](lab/README.md).
The side-by-side build below is independent. It supplies the pinned worker payload
for a Lab build on the build machine. Testers can install the Lab ZIP directly.

See [TESTING.md](TESTING.md) for the install procedure and comparison
matrix. This is a private Android experiment. The package ID is
`com.droiddeck.launcher.zero`. The source namespace stays unchanged for
JNI. The regular app's data, signer and binaries are independent.

## Runtime

- The Steam landing page, frontend and session Frame Generation menus,
  and a separate launcher activity share the same Compose panel.
- `ZeroLab.kt` publishes app-private configuration files by atomic rename.
  The compositor reads changes to SR and FG, and the Vulkan layer polls
  at 500 ms intervals. Writes to the two files are individually atomic.
  Allow time for a new history to settle when comparing modes.
- The Vulkan manifest is published via the session's game environment.
  The app preserves the stored DD environment and the other layer names.
  Selecting Omit leaves the game environment untouched on the next launch.
  Per-game overrides and games that bypass the configured loader can prevent
  injection. Check for an advancing Vulkan frame index before trusting a cap.
- `native.py` modifies only disposable copies of the pinned native sources.
  It switches the path and replaces the external listeners with private
  socket pairs. `zero_child.h` runs signed APK executables next to the
  compositor library, using the app UID. The child receives its own socket
  and explicit environment. A waiter reaps it on exit. Closing the client
  ends the worker. This build never starts the cDSP or calls a root shell.
- Paired operation uses the same per-pair VTCM policy and residual identity
  checks as the [suite](../PAIR.md). The in-app test builds on
  `pair_probe.cpp`, supplies four deterministic in-memory patterns and
  discards its sample after range checks. The result is in the app's
  cache as `zero-test.txt`. No game captures or personal data are packaged.

## Build inputs

1. Use the [suite build steps](../README.md) through the worker, layer and
   compositor builds. Pass **-ZeroLab** to `build_overlay.ps1` in a fresh
   staging tree. Set `KIT` to the resulting tree and `B` to the directory
   that contains `native/build.json`, the compositor and the worker probe.
   They may be the same directory. Use a clean publisher APK's Wayland and
   C++ libraries for the ABI check. Keep the matching v73 QAIRT 2.52.0.261104
   runtime and the two precompiled contexts in `PAYLOAD` with filenames
   listed in `prepare.py`. Set `SDK` to that SDK's root for its notices.
2. Place the matching DroidDeck 0.8.0085 arm64 APK in `B/official.apk`.
   Verify the release signer against the publisher's repo. The script also
   requires the exact APK digest and all 13 add-on pack pins. For this build
   the verified release supplies the existing runtime files, including Rust
   and Vulkan bridge binaries. Kotlin, the compositor, the probe and the Zero
   workers are built separately. Only the two generated ART profiles are
   excluded from runtime byte comparison.
3. Export DroidDeck commit `c83d4bcec255bae98a2754b84294507ee485f8cd`
   with `git archive --format=tar` into `B/pinned.tar`. Extract that tar into
   an empty `LAB/dd` in a Linux filesystem. Use disposable directories only.
   The script restores the edited source files from the archive on each run.
4. Use JDK 17, Android SDK 34, build tools 35.0.0 and a populated Gradle
   cache. Set `ANDROID_HOME`, `LAB`, `B`, `KIT`, `SDK`, `PAYLOAD`,
   `KEY_STORE` and `KEY_PASSWORD_FILE` to absolute paths. The last two refer
   to a private PKCS12 signing key and its password file. Keep both out of
   version control and tester bundles. Run `bash build.sh` from here.
   The Android build uses offline Gradle with the publisher's prebuilt
   runtime. The script checks v2/v3 signatures, alignment and all expected
   APK runtime files, including the replacements. Reject a mismatched set.

## Thor verification on December 17

The final signed package installed over the first private build and retained
A and B. Both the launcher and the in-app Steam page opened the controls.
Tests covered configuration readback, A/B recall, reset, native library load,
and the paired test from the dialog. The final run checked the residual
layout at 2,073,600 positions, observed non-neutral corrections and completed
14 generation calls (eight warm-up and six measured), zero reloads and zero
losses. HTP averaged 5.12 ms over 16 inputs. No new daemon remained.
The measured synthetic loops took 11.52–14.99 ms each. They exclude the
game, Vulkan work, display queue and scanout.

The separate Steam environment was left signed out. Live game injection,
in-session changes and pacing in this exact APK still need gameplay tests.
[Pathogenic](../PATHOGENIC.md) used the preceding instrumented compositor
and separately launched workers. Its two unexpected exits remain relevant.

## Build the overlay for an existing installation

Use a fresh export of the same pinned commit for this target. Pass
`-DroidDeckLab` to `build_overlay.ps1` with a new staging output root `Z`.
It writes a separate compositor and probe under `Z/native`. Set `B` to
the input directory with `pinned.tar` (git archive), `official.apk` and
the exact signed standalone APK. The scripts validate SHA-256 pins before
use. Keep both releases and their signing material private.

On the same Linux build host, set `DD` to the extracted checkout and
`ZLAB` to a disposable work directory. Use the SDK, keystore variables
and offline Gradle cache above with build tools on PATH. Run
`python3 -B lab/build_lab.py` and then `python3 -B lab/bundle.py "$Z"`.
Check the signer and resource counts. The ZIP includes only the signed
runtime, metadata, pinned installer and instructions.

The Lab path leaves the base manifest, class loader and installed libraries
in place. It links against the release resource IDs and packages the linked
resources and DEX into the runtime APK's assets. Startup checks the runtime
signer and version before loading the compositor from its native directory.
Workers inherit a private socket. Only the launch copy of the environment
changes. The stored per-game data and pre-existing jitter configuration
stay intact. Zero worker assets live in `files/zero-lab`.

The dual-display frontend uses default focus entry for the pane and rail
while retaining explicit page selection and controller actions. Earlier
candidates could redirect automatic focus to a detached control while
restoring a page, which crashed on startup with a populated library.

## Phone build 02

Use the same pins and tool versions as Zero 01. On Linux, set `HEX` to
Hexagon SDK 6.4.0.2, `SDK` to QAIRT 2.52.0.261104, `NEURON` to the
workspace's `tools/thor-npu/zerofg`, `RPC` to `tools/thor-npu/flow/rpc`,
and `MODEL` to `tools/thor-npu/selftest/selftest_model.cpp`. Set `KIT` to
the matched runtime from the original build including ZeroSR15/20 quantized
plans. Run `bash phone/compile.sh` with `OUT` pointing at a fresh output.
Use clang++ 18 and the Ubuntu libc++ runtime. If locally unpacked, pass
its library directory in LD_LIBRARY_PATH for that script only and set
QNN_HOST_LIBS for the Python build.

Set `V` to a new directory with the pinned DD export under `dd/`, `OLD` to
the original B input containing Zero 01, and `B` to the new output. Build
owner720 and owner1080 there with the same commands as build_neuron_fg.ps1,
using relative source filenames for the generated stub and stripping debug
information. Use the original APK's payload, signing variables and Gradle
cache. Put Android build tools and apkanalyzer on PATH. Use
`GITHUB_HEAD_REF="Zero Lab 02"` with the same DROIDDECK_SOURCE_COMMIT,
unset GITHUB_ACTIONS, DROIDDECK_PR_NUMBER and SGDB_API_KEY. Run
`python3 -B phone/build.py` then `bash phone/test_phone.sh`.

The script checks both models against their exact input and output shapes
and verifies v81, SoC 87, stub equality, APK signature, alignment and
runtime contents. The JVM test runs Phone.kt against eight simulated
device configurations. Neither check proves that a handset accepts the
DSP libraries. The private integration repo includes a shorter path to
rebuild the UI against the released APK's runtime.
