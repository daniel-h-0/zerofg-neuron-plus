# DroidDeck Zero for Android

Use the [private Zero 03 release](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-03)
for the signed arm64 APK and matching source ZIP. **Zero 04 is a private
development candidate.** Follow its extra steps only if you have that APK.
The two versions share one package and have different report IDs.

## Install and check

1. Install the APK in the primary Android profile. No root, ADB, game or
   Steam sign-in is needed for the checks. **DroidDeck Zero** has its own
   library and data, separate from regular DroidDeck. A matching signature
   allows an update over an earlier Zero build. Stop on a signature conflict.
2. With no game running, open **Zero Lab → Checks** from the app drawer.
   Confirm the version in the footer. Zero 03 shows
   **DroidDeck Zero 03 · DD 8283f43 / 1aa579ca31**.
3. On Zero 04, run the [individual checks](#zero-04-independent-checks) first.
   The latest candidate shows approximate elapsed time including setup and
   cleanup. On Zero 03 or a build without timings, note roughly how long
   each check takes. Run **Test NPU SR + Neuron+** if available. Otherwise
   include the device line. After a failure, **Copy test report** before
   the next test. If the app closes, stop and report the last button tapped.
4. On Android 9 (API 28) or newer, run **Test Grid Lite + ZeroFG on
   system GPU**, then **Test Grid Lite + ZeroFG on Turnip** if offered.
   Test drivers leave game settings unchanged. Switching drivers clears
   the Turnip result. On Android 8, skip both GPU checks even if listed.
5. Copy the report again before closing the app. Paste it with any manual timings
   in the [private test thread](https://github.com/daniel-h-0/zerofg-neuron-plus/issues/1#issuecomment-7878419750).
   Nothing is sent automatically. The report includes the chip, Android
   API level, settings, checks, recent counters and any gameplay samples.
   It excludes game titles, screenshots and logs.

NPU checks require Android 13+, a supported v73 device or experimental
SM8850 / v81, and FastRPC access to an active DSP. Detection alone cannot
confirm execution. Zero never starts the DSP. A **Last SR step** on a
failed check identifies the last reported startup operation. The cause
can still be a later timeout, loader error or failed recovery.

## Zero 04 independent checks

Run one at a time. Continue after a failed verdict while the app stays open.

| Button | What a pass verifies |
|---|---|
| **Test NPU SR only** | Six changing 720p → 1080p super-resolution outputs and their residual layout |
| **Test Neuron+ 720p only** | Six 720p midpoints across both generation buffers |
| **Test Neuron+ 1080p only** | Six 1080p midpoints across both generation buffers |

Only **Test NPU SR + Neuron+** checks the two workers together. It passes
the 1080p SR output to the 1080p Neuron+ worker, so a 720p Neuron+ failure
does not block it. Copying the report includes separate verdicts and shows
which tests were skipped. Results last until cleared or the app restarts.

## Next steps

- For motion, pacing and frame delivery, use the [gameplay comparison](../TESTING.md).
  A compute check cannot establish what reached the screen.
- Zero 03 includes the Skyrim jitter verification fix. Zero 04 (version
  code 25) adds [new profiles and optional Neuron+ fitting](../README.md#development-profiles).
  Use each APK with its own frontend export. For an older build, see the
  [Zero 02 archive](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-02).
- To remove Zero, back up its saves and uninstall **DroidDeck Zero**
  (`com.droiddeck.launcher.zero`). Both icons belong to that package.
  Leave regular DroidDeck installed.
