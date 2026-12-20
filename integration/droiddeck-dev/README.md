# DroidDeck Zero development source

Use the [Zero 03 release](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-03)
for the signed APK and its matching source archive. The release includes Skyrim phase
verification. This directory tracks later development. See [phone checks](thor-npu/ideas/jitter_trial/suite/droiddeck/phone/README.md)
for the system GPU and NPU comparisons. Physical acceptance on SM8850 remains open.

## Development changes

- [Continuous Grid](thor-npu/ideas/jitter_trial/README.md) handles fractional dimensions directly.
  Both Lite and Full now project their weights once per geometry. Compare the model and
  pixels against [ZeroSR](https://github.com/daniel-h-0/ZeroSR/tree/main/direct15).
- [Temporal Lite pacing](thor-npu/ideas/jitter_trial/suite/droiddeck/README.md) defaults to Off.
  At 40 fps with Neuron+ ×3 in the recorded Skyrim scene, Adaptive reduced the 95th percentile
  time to the output fence from 65.30 to 44.68 ms. Median time rose from 28.53 to 35.72 ms
  and throughput dropped from 39.89 to 38.98 groups/s. The app reports when the requested
  policy is paused. The [scorer and trace patch](thor-npu/ideas/jitter_trial/suite/PACING.md)
  measure delivery gaps separately from fence waits.
- [Shared motion](BUILDING.md#shared-motion-bench) stages an optional mode 70 producer alongside
  ZeroSR. The app and standalone mode 71 builds do not enable this experiment.

## Known issues

The phone test still needs a successful paired worker report on SM8850. A startup step
alone cannot identify the failing component. The older buffer-device-address refusal and
vertical direction investigation are documented in the [December 19 snapshot](HISTORY-02.md).
The current integration includes the feature-chain copy and phase checks.

[Lab answers](LAB-ANSWERS.md) · [Build and test](BUILDING.md) · [Source hashes](EXPORT.json)

## What is here

| Path | Content |
|---|---|
| [thor-npu/ideas/jitter_trial](thor-npu/ideas/jitter_trial) | The integration tree, 288 files, unedited: game layer, compositor hook and shaders, the Neuron+ backend, both NPU workers, the Android front end, tests and measurement records |
| [thor-npu/zerofg](thor-npu/zerofg) | 61 base overlays and eight optional shared-motion files, including offline experiments on Neuron+ ×2 after jitter reconstruction (58 files under `adaptive/joined`, see below), the optional pair-timing header in two forms, and the workspace's own README for the resident bench |
| [engine-since-zero-02.patch](engine-since-zero-02.patch) | The changes since Zero 02 to 18 engine files that this repository does have |
| [zerofg-c9c8f14-clean-sync.patch](zerofg-c9c8f14-clean-sync.patch) | A small synchronization fix for the public ZeroFG source, described in [LAB-ANSWERS.md](LAB-ANSWERS.md) |
| [EXPORT.json](EXPORT.json) | The workspace commit, the patch proof and a SHA-256 for every exported file |
| [BUILDING.md](BUILDING.md), [build_workers.sh](build_workers.sh) | Written in this repository on 19 December, not exported: how to build the client, the owners and the v81 and v73 workers from a fresh clone |

The export keeps the workspace layout below `tools/thor-npu`. Some older lab notes
link to offline workspace fixtures. No game captures or worker binaries are included.

### Applying the engine patch

Use [prepare_engine.py](prepare_engine.py) from a clone containing commit `108f5eb4`. It verifies
the [export hashes](EXPORT.json), extracts the engine base recorded there, applies
[neuron.patch](../droiddeck/neuron.patch) followed by [engine-since-zero-02.patch](engine-since-zero-02.patch),
and adds only the listed engine files and worker build script. It leaves the checkout untouched.

**Do not apply the two patches directly to the standalone engine.** Both can apply without conflicts
while silently including the mode 71 changes. The development snapshot uses mode 70.

```sh
python3 integration/droiddeck-dev/prepare_engine.py ../neuron-dev
cd ../neuron-dev
bash check.sh
```

Against the pinned mode 70 snapshot, 16 of the 18 patched files match the original workspace copies. `bench/resident/adaptive/profile.sh`
and `bench/resident/present/link/INLINE.md` keep this repository's path and wording where the two already
differed.

Checked on that result: the repository's host tests, `bash check.sh`, pass with g++ 13 on Linux, all 26 checks
at 720p and 1080p.

Built from this repository on 19 December, on a Linux host only: the inline client (plain and with the
timing read), both owners and the HVX workers for v73 and v81, with the Android NDK and the Hexagon SDK.
[BUILDING.md](BUILDING.md) has the commands. Use `build_workers.sh` for the owners:
`bench/resident/build.sh` leaves out the 128 KiB stack setting that the app's owners link. None of these
binaries has run on a device. An earlier version of this paragraph named different paths to the RPC helpers
as the obstacle to building here. That was wrong: the four `tf_*` helper sources in `rpc/` differ from the
workspace's in comments only.
