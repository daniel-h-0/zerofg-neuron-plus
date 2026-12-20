# DroidDeck Zero development and original Zero 01 build notes

For no-root testers, use [DroidDeck Zero 03](phone/README.md). The phone
edition retains the separate package and adds an SM8850 / v81 path with
explicit worker selection and a copyable diagnostic summary.

In Zero 03, **Test NPU SR + Neuron+** can include a
**Last SR step** in the Checks verdict and copied report if the pair stops
before proving the residual layout. The app asks only the fixture's SR child
to emit fixed startup tags. Older workers omit the tags. The UI translates
known values and drops unrecognized text. A step records progress and may
precede a timeout, a loader failure or a failed fallback. Use it to pick
the next check. It cannot establish the cause by itself.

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
  Selecting Omit leaves the game environment untouched on the next launch,
  apart from entries left by an earlier Zero or jitter trial install. The
  launch copy drops those and the stored file keeps them.
  Per-game overrides and games that bypass the configured loader can prevent
  injection. Check for an advancing Vulkan frame index before trusting a cap.
- `ZeroSettings.encode()` derives the layer's queue lines on every write.
  `queue_us` carries the saved maximum wait on a paired route only. For
  Grid Lite with Neuron+ or ZeroFG GPU generation, jitter on and a source
  cap of exactly 60, it writes `queue_us=25000` and `queue_next=2`. A layer
  that knows `queue_next` then moves the receipt check and the cap to the
  entry of the next present. An older layer ignores that line and applies
  `queue_us` after each present. Either wait needs a compositor that writes
  a receipt on the Grid Lite route. No other case has a `queue_next` line.
  A paired route never gets one, because the layer cannot identify it. The
  choice is not a saved setting, so profiles stay
  readable across builds. Device tests of those two routes at 60
  used diagnostic builds, RGSS 4 and ×2. For the two
  presets at 60 the writer reproduces the files of those runs. Their hashes
  are in `test/ZeroCoreTest.kt`. The same lines are written for Grid 2 × 2
  and for ×3 and ×4, which were not measured.
- **Frame pacing at 40 fps** is experimental. Select temporal Grid Lite,
  RGSS4, Neuron+ ×3, phase lag 0 and a source cap of 40 with the layer enabled.
  Off is the default. Fixed preserves the earlier switch (`lite_pacing=1`).
  Both Fixed and Adaptive request a post-present submission receipt with a
  25 ms deadline including present time. Neither emits `queue_next`.
  Changing route suspends the option. Choosing a preset clears it. Older
  builds may reject profiles with this key. Select Off and save before
  downgrading. Paired wait settings and the 60 fps policy stay independent.

  Adaptive (`lite_pacing=adaptive`) adds only `queue_feedback=1` in the layer.
  It advertises support with a flag in the existing phase record. A locked,
  ordinary 1280×720 to 1920×1080 Lite recording can then arm the actual ×3
  Neuron submission. The worker times its existing input fence. For a fresh
  observation above 9 ms the compositor suggests an extra quarter of the
  excess up to 1.25 ms. The layer applies this once to a matching receipt.
  Misses retain the source cap. Other sizes retain Fixed behavior. Old
  layers never advertise the flag and old compositors never extend the
  period. Both the receipt and ledger sizes are unchanged.

  In the private t78 Skyrim SE orbit test (720p to 1080p, game capped at 40,
  four 30 s samples per arm), completion p95 fell from 68.09 to 43.38 ms
  vs the game cap alone. Median rose from 28.26 to 29.20 ms and throughput
  fell from 40.00 to 39.86 groups/s. One paced window reached 69.82 ms p95.
  These are compositor entry to output fence times. They exclude scanout
  and any extra wait inside the game. The diagnostic build exercised the
  settings via native files. The UI switch itself was tested offline.

  In t80, five 30 s windows per setting on the same Skyrim SE save
  measured Fixed at 39.80 groups/s and Adaptive at 39.11. The median
  rose from 25.82 to 33.52 ms. The p95 fell from 64.16 to 44.06 ms,
  and groups above 60 ms fell from 348 of 5,972 to zero of 5,869.
  The p95 interval between group submissions rose from 26.55 to 28.36 ms,
  while intervals above 33⅓ ms fell from 64 to 12. The GPU timestamps
  and logs can perturb timing. The private diagnostic selected the
  policy directly. The integrated option adds the capability flag,
  route checks and a fresh sample requirement on game changes.

  In t82 the app wrote the predicted files on Thor. The diagnostic
  overlay used the integrated layer, compositor and Zero 03 workers.
  Keep these results separate from t80. The build logged offer identity
  and sync fences without the GPU timestamp commands. Measured on the
  same save and 40 fps limit in interleaved 30 s outdoor orbit windows.

  | Policy | Windows | Groups/s | Fence median / p95 (ms) | Over 60 ms | Submit gaps over 33⅓ ms |
  |---|---:|---:|---:|---:|---:|
  | Fixed | 5 | 39.89 | 28.53 / 65.30 | 344 of 5,987 | 52 |
  | Adaptive | 8 | 38.98 | 35.72 / 44.68 | 0 of 9,359 | 13 |
  | Trial at 10 ms | 8 | 39.16 | 33.68 / 44.31 | 0 of 9,401 | 29 |

  Keep the 9 ms threshold. At 10 ms the median advantage reversed in
  the final three windows. Three gaps exceeded 60 ms in one window.
  The longest was 77.18 ms after a 74.94 ms gap at entry, even though
  the group took just 23.91 ms to reach the fence. Both adaptive policies
  had zero cuts. The [trace patch and scorer](../PACING.md) include
  the 10 ms trial as variant 7. The
  experiment covers one scene and excludes scanout and the game’s own
  wait. A receipt written by the compositor can still miss the producer's
  deadline. No settings or defaults changed.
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
- **Log layer counters from the next game start** on the Frames page
  (`layer_log=1`, off by default) is a diagnostic for finding out why a
  game's draws are or are not shifted. On, a game started with the Vulkan
  layer writes the layer's log to `jitter-trial.log` in Zero's directory
  (`files/jitter-trial`, or `files/zero-lab-02` for the Lab), which is
  app-private. The file can hold several launches: each process prints its
  own `settings:` line and every line carries the process id. The app
  removes the file only when it is longer than 1 MiB at a publish of the
  game environment with the switch on. The layer adds one line every 5 s,
  about 140 KiB an hour, with totals since the line before, and a second
  `queue cap=` line each time while the layer's file sets `queue_us` above
  0, which adds to that size. In
  `draws N (M jit)`, N is the number of draw calls inside render passes and
  M the number of them the layer shifted. A call counts once whatever its
  instance or indirect draw count, and M leaves out frames whose shifted
  passes did not all use the offset expected for that frame.
- When a jitter history is asked for and none is running, the readings give one
  line that says why (`ZeroSummary.reason`). It is chosen by numbers only: the
  layer's `layer.state` and the compositor's `hold.live` (formats and codes in
  the [layer's readme](../../README.md)). The layer's line is no sample, so the
  2.2 s limit does not apply to it. Helper processes write lines too. The game
  is the process whose frames the ledger carries, and its line counts if it was
  written since the session began. Without a recent ledger no process presents
  through the layer, and the game is the process that last gave a reason since
  the launch began (the session's start, or the last profile change). The
  compositor's hold counts when it names the ledger's process. A compositor
  without `hold.live` has only the skip flag of `sr.live`, and a layer without
  `layer.state` gives the former wait line. The process ids select and are not
  shown or reported.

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
