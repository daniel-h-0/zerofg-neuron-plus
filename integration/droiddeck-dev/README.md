# DroidDeck Zero development source

**Use the [Zero 06 private pre-release](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-06)** for the latest signed no-root APK (`DroidDeck-Zero-06-arm64.apk`), rooted overlay ZIP (`Zero-Lab-02-0525a46.zip`), and matching source archive. [Zero 05](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-05), [Zero 04](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-04), [Zero 03](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-03) and [Zero 02](../droiddeck/README.md) remain available for comparison.

**Zero 06 is for DroidDeck `0525a46`, as is Zero 05.** It keeps more detail and flickers less while the picture moves. Since Zero 05, ZeroSR's two temporal stages (four-phase resolve, then TSR) are replaced by one recursive, jitter-aware accumulator (`tsr=1`, the default; `tsr=0` keeps the four-phase resolve). [How ZeroSR adds up frames](thor-npu/ideas/jitter_trial/TEMPORAL.md) explains it with drawings and pictures. Both packages carry a launch fix that DroidDeck version needs. Its report ID is on the release page. For DroidDeck `8283f43`, use Zero 04.

## Zero 06 testers

| Target | How it runs |
| --- | --- |
| [DroidDeck Zero 06](thor-npu/ideas/jitter_trial/suite/droiddeck/phone/README.md) | Side-by-side app with its own data. No root required. Open **Zero Lab → Checks** in this installation. |
| [Zero Lab 02](thor-npu/ideas/jitter_trial/suite/droiddeck/lab/README.md) | Optional rooted overlay for regular DroidDeck at `0525a46`. It uses that installation's library, sign-in and settings. |

The [Linux build](BUILDING.md#complete-android-candidate) produces the app first. The optional overlay reuses its signed worker payload and has its own installer. The overlay version is independent of the app version.

## What to try

- With the game closed, run [Checks](thor-npu/ideas/jitter_trial/suite/droiddeck/phone/README.md#individual-checks).
  Test system GPU and Turnip separately. The NPU checks isolate fixed SR,
  fractional SR and each Neuron+ size. The pair uses a 720p correction
  and 1080p generation. It can run even if 720p generation failed.
- In [Profiles](thor-npu/ideas/jitter_trial/suite/droiddeck/README.md#development-profiles)
  choose GPU or NPU independently for scaling and generation.
  **Fit to NPU** pads or resizes only the generation copy.
  If the NPU is unavailable, choose a GPU profile explicitly.
- For [Skyrim SE at 75% on Thor](thor-npu/ideas/jitter_trial/suite/SKYRIM.md),
  start with **30 → 120** or **Lite + N+ 30 → 120**. Both recorded about
  120 output slots/s with Grid correction and jitter history
  each above 99%. Check both percentages. A high rate can hide lost detail.
  These runs did not measure how many frames reached the panel. They used
  an earlier release's four-phase resolve, not the accumulator.
- For 75% game input and native output, set the session to **Match screen**.
  With **Start without Steam**, set **Game resolution** to **75%**.
  [Scaling both](thor-npu/ideas/jitter_trial/suite/droiddeck/README.md#render-size-and-neuron-fitting)
  applies the second percentage to the smaller session.

## Known issues

- DD-Turnip v1.8.0, which DroidDeck's `auto` driver setting picked on our
  Thor (Adreno 740), can hang the GPU when it is full (22 December 2026). Our
  Thor now runs a corrected copy.
- The paired check still needs confirmation on SM8850. For a startup
  failure, send the last completed check and the copied report. See the
  [lab answers](LAB-ANSWERS.md) and [Zero 02 history](HISTORY-02.md).
- [Lite pacing at 40 fps](thor-npu/ideas/jitter_trial/suite/droiddeck/README.md#frame-pacing)
  defaults to Off. Adaptive can stay on spatial reconstruction at 720p
  after launch or a settings change. If jitter history stays at zero,
  use Fixed. See the [pacing tests](thor-npu/ideas/jitter_trial/suite/PACING.md).
- With GPU generation in Skyrim at 810p, start at 30 ×3. A separate
  [diagnostic run](thor-npu/ideas/jitter_trial/suite/SKYRIM.md#810p-diagnostic-follow-up)
  lost history at 40 ×3 and ended with a GPU hang in the game's context.
  The cause is unknown.
- With NPU SR and Neuron+, choose Normal or Early first. Current and
  Parallel can miss the correction deadline even at 30 fps.

## Engine changes

[Continuous Grid](thor-npu/ideas/jitter_trial/README.md) handles fractional
input and output sizes. The GPU projects Lite or Full weights once per
geometry. The fractional NPU path extracts Lite features at source
resolution for GPU reconstruction. At 1440×810 → 1920×1080 on Thor,
[median graph time](thor-npu/ideas/jitter_trial/suite/HTP.md#continuous-grid-lite-on-thor)
fell from 6.95 to 2.02 ms. That excludes transfers and rendering.
[Host checks](BUILDING.md#cross-repository-checks) compare models and pixels with ZeroSR.

[Camera fitting](../../docs/validation.md#shared-search-and-camera-scratch)
uses one worker buffer to reduce stack use. [Shared motion](BUILDING.md#shared-motion-bench)
is a separate mode 70 experiment. It stays off in the Android app and
the standalone mode 71 engine.

## What is here

| Path | Content |
| --- | --- |
| [thor-npu/ideas/jitter_trial](thor-npu/ideas/jitter_trial) | Android frontend, game layer, compositor, shaders, workers, tests and measurements |
| [jitter_trial/TEMPORAL.md](thor-npu/ideas/jitter_trial/TEMPORAL.md) | How the temporal stage works, with drawings, pictures and a glossary |
| [jitter_trial/truth](thor-npu/ideas/jitter_trial/truth/README.md) | Bench for the temporal stage: rendered scenes with a known true picture, replay through the real compositor code, scores |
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
