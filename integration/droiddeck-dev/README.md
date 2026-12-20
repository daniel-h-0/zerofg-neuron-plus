# DroidDeck Zero development source

**Zero 04 is a private build candidate.** For the signed Zero 03 APK with Skyrim jitter verification and its matching source, use the [Zero 03 release](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-03). [Zero 02](../droiddeck/README.md) remains available for comparison.

## Zero 04 candidate

| Target | How it runs |
| --- | --- |
| [DroidDeck Zero 04](thor-npu/ideas/jitter_trial/suite/droiddeck/phone/README.md) | Side-by-side app with its own data. No root required. Open **Zero Lab → Checks** in this installation. |
| [Zero Lab 02](thor-npu/ideas/jitter_trial/suite/droiddeck/lab/README.md) | Optional rooted overlay for regular DroidDeck at `8283f43`. It uses that installation's library, sign-in and settings. |

The [Linux build](BUILDING.md#complete-android-candidate) produces the app first. The optional overlay reuses its signed worker payload and has its own installer. The overlay version is independent of the app version.

## Development changes

- [Independent checks](thor-npu/ideas/jitter_trial/suite/droiddeck/phone/README.md#zero-04-independent-checks) isolate fixed SR, 75% Lite features and each Neuron+ size. The pair combines a 720p correction with a base image for the 1080p Neuron+ worker. It runs even if the 720p generator fails.
- [Profiles](thor-npu/ideas/jitter_trial/suite/droiddeck/README.md#development-profiles) include GPU-only generation. For a 120 Hz panel, try **30 → 120** or **Lite + N+ 30 → 120**. Both held [about 120 submissions/s on Thor](thor-npu/ideas/jitter_trial/suite/droiddeck/README.md#skyrim-at-75-input) at 75% input in Skyrim. **Fit to NPU** resizes or pads only the frame generation copy. If the NPU is unavailable, Neuron+ skips generation.
- [Continuous Grid](thor-npu/ideas/jitter_trial/README.md) handles fractional input and output sizes directly. The GPU projects Lite and Full weights once per geometry. The fractional NPU route extracts Lite features at the source size for GPU reconstruction. [Host checks](BUILDING.md#cross-repository-checks) compare the model and rendered pixels with ZeroSR.
- [Grid Lite on Thor](thor-npu/ideas/jitter_trial/suite/HTP.md#continuous-grid-lite-on-thor) now mirrors the outer pixel at the borders of both convolutions. At 1440×810 → 1920×1080, median graph execution fell from 6.95 to 2.02 ms. The final packed feature planes matched at all 11 tested sizes, including portrait and 4K output.
- [Camera fitting](../../docs/validation.md#shared-search-and-camera-scratch) reuses one worker buffer to reduce stack use. The original motion search arithmetic stays in place.
- [Temporal Lite pacing](thor-npu/ideas/jitter_trial/suite/droiddeck/README.md#frame-pacing) defaults to Off. Against Fixed in the recorded 40 fps Skyrim scene, Adaptive reduced the fence p95 from 65.30 to 44.68 ms but raised the median from 28.53 to 35.72 ms. The [pacing study](thor-npu/ideas/jitter_trial/suite/PACING.md) separates output fence waits from delivery gaps.
- [Shared motion](BUILDING.md#shared-motion-bench) is a separate mode 70 experiment with ZeroSR. The Android app and standalone mode 71 engine leave it disabled.

## Known issues

The paired check still needs confirmation on SM8850. Missing NPU access suspends the selected NPU profile, including any GPU stage. Select a GPU profile explicitly to continue with Zero. A startup step records progress and cannot establish the cause of a failure. See the [lab answers](LAB-ANSWERS.md) and [December 19 snapshot](HISTORY-02.md) for the earlier buffer-device-address refusal and vertical direction investigation.

## What is here

| Path | Content |
| --- | --- |
| [thor-npu/ideas/jitter_trial](thor-npu/ideas/jitter_trial) | Android frontend, game layer, compositor, shaders, workers, tests and measurements |
| [thor-npu/zerofg](thor-npu/zerofg) | Additional engine files and optional shared-motion experiments |
| [engine-since-zero-02.patch](engine-since-zero-02.patch) | Changes to existing engine files since Zero 02 |
| [zerofg-c9c8f14-clean-sync.patch](zerofg-c9c8f14-clean-sync.patch) | Separate synchronization fix for the public ZeroFG source |
| [EXPORT.json](EXPORT.json) | Workspace revision, patch comparison and hashes of the listed files |

The export preserves the workspace layout under `tools/thor-npu`. Some older notes refer to external fixtures. The tree excludes game captures and worker binaries.

### Applying the engine patch

Use [prepare_engine.py](prepare_engine.py) from the repository root. It verifies the manifest, extracts the recorded `private_repo_main` commit (`108f5eb4`), applies [neuron.patch](../droiddeck/neuron.patch) and [engine-since-zero-02.patch](engine-since-zero-02.patch) in order, then copies the listed engine files and [worker builder](build_workers.sh). The checkout stays untouched.

**Do not apply the patches directly to standalone HEAD.** Both can apply cleanly while pulling mode 71 code into the mode 70 build.

```sh
python3 -B integration/droiddeck-dev/prepare_engine.py ../neuron-dev
(cd ../neuron-dev && bash check.sh)
```

Use a new output directory. The [build guide](BUILDING.md#commands) continues from this tree with the Android client, owners and v73/v81 workers. The [simulator check](BUILDING.md#check-shared-motion-search) runs from the repository root.
