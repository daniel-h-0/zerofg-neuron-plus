# DroidDeck Zero 03 for Android

Use the [private Zero 03 release](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-03)
for the signed APK and matching source. Install alongside DroidDeck. In **Zero Lab → Checks**,
run **Test Grid Lite + ZeroFG on system GPU**, then **Test NPU SR + Neuron+**.
Use **Copy test report** even if a test stops early. See the
[phone test request](https://github.com/daniel-h-0/zerofg-neuron-plus/issues/1#issuecomment-7878419750)
for the comparison. SM8850 support remains experimental.

Zero 03 includes the Skyrim phase verification fix. This development tree also has
[optional Lite pacing](../README.md) and the updated continuous Grid shader.
The packaging scripts retain the release version. Use the release archive to
reproduce Zero 03 and assign a fresh version before distributing a new build.

## Archived Zero 02 instructions

**[Download the arm64 APK](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-02)** · [Source and measurements](https://github.com/daniel-h-0/zerofg-neuron-plus/tree/main/integration/droiddeck)

## First test without a game

1. Sign into GitHub with a collaborator account and download **DroidDeck-Zero-02-arm64.apk**. Use the APK under Assets. Install it in the primary Android profile. No root, ADB or PC is required. If Android asks, allow installs for the app opening this file, then turn that permission back off.
2. Open **Zero Lab** in the app drawer. The other icon, **DroidDeck Zero**, opens the full launcher. This build installs alongside normal DroidDeck. Your existing Steam library and sign-in remain with that installation. Zero 01 users can update in place. If Android reports a signature conflict, stop and check the package before doing anything to the original app.
3. Open **Status**. If offered, run **Test both NPU workers** with no game open. This uses a synthetic 720p input, checks the spatial output layout and asks Neuron+ for six midpoints after warm-up. A pass checks the compute path only. If the test fails, times out or is unavailable, use **Lite + GPU**.
4. Tap **Copy test report** and paste the short summary into the private conversation. It includes the chip family, Android API level, selected settings, test result and frame counters. Nothing is sent automatically. No account details, full logs or save files are needed.

The first useful result is the Status report, even if the phone has no NPU access. No game download is required for this check. DroidDeck can initialize its own Linux environment on first launch. Allow several GiB of free space.

## First game comparison

Use a game already known to hold a stable frame rate. Start at **1280 × 720** input and **1920 × 1080** output. Choose **120 Hz** when available. Record the driver versions for the game and the compositor separately. A compatible Turnip build is preferred. If the phone already has a working driver, keep that baseline. Disable other upscalers and extra frame caps for this comparison.

Open **Steam → Zero Lab** before launch. Keep **Load** selected for the Vulkan layer. In game, use **Frame Generation → Zero Lab**. Changes are global within this test app. Compare the same motion twice and allow a few seconds to settle between switches.

| Test | A | B | Check |
|---|---|---|---|
| Any supported Vulkan device | All off | Lite + GPU | A slow pan across text, railings and the HUD. Look for flicker or doubled edges. |
| Separate SR from FG | Lite + GPU with FG off | Lite + GPU | The same turn with one generated frame between inputs. |
| Paired test passed | Lite + GPU | Paired 60 | Compare responsiveness and pacing. Check HTP coverage and Neuron+ pair time. |
| Isolate the queue wait | Paired 60 | Paired 60 with maximum wait off | Count missed corrections. The 25 ms value is a ceiling. |

Select the first setup, **Save A**, then the second and **Save B**. Switch with **Load A / Load B**. **Reset** returns generation to DD and turns off ZeroSR, jitter and pacing. **All off** also suppresses DD generation. To remove the game layer, select **Omit** and start a new session. Restore **Load** and restart before testing pacing or jitter again.

Under **Status**, an advancing Vulkan frame number confirms that the layer sees presents. An idle pattern can be intentional for 2D scenes, TAA or scaled inputs. HTP counts timely NPU corrections out of 30 new inputs. Neuron+ reports the last completed pair. These counters cannot establish display FPS. Add the title, driver versions, settings and one observation to the report. A short crop is useful if a defect repeats.

## Compatibility and removal

- The GPU comparison uses Grid Lite and ZeroFG ReallyZero. It requires compatible Vulkan features. A missing NPU never triggers an automatic switch to GPU motion.
- Android 13+ with exposed FastRPC is required for the included NPU workers. This build targets v73 devices identified by DroidDeck and experimental **SM8850 / v81**. Android can expose a device node and still reject app DSP access. Only the paired test checks execution. Other chips can use the GPU profiles.
- The app does not activate a disabled DSP, change boot settings or install a service. If a test fails, share the report and use a GPU profile. There is no need to root the phone.
- To remove the experiment, preserve anything saved in the new app first. Remove **DroidDeck Zero** (`com.droiddeck.launcher.zero`). The two icons belong to the same package. Leave regular DroidDeck installed.

## Build

DroidDeck 0.8.0085 at `c83d4bc`. This is a private test build. Zero 02 has been cross-compiled, signed and checked offline. The earlier v73 worker path passed on Thor. The v81 build still needs a physical test. Keep the APK within the private test group.

- APK SHA-256 `a20267728c8579fce70c97d176d58eb237532437df033eaa617cb6d7928fd73f`
- Signer SHA-256 `0fc8c0e681fdd383a17e763f32940898e48099670876f6f90234068eb84ac8f2`
