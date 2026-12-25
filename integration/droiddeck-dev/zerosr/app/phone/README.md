# DroidDeck Zero for Android

Use the [Zero 13 test pre-release](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-13)
for the latest signed arm64 APK (`DroidDeck-Zero-13-arm64.apk`), matching source ZIP,
and optional rooted overlay (`Zero-Lab-02-cc7a51d.zip`). Both are for a newer DroidDeck than
[Zero 12](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-12), and DroidDeck's setup work every
five minutes waits for the game to end. In these two DroidDeck lists
the SD card again on the cores games leave free, much faster than in
[Zero 11](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-11). In these three DroidDeck's own
[background work](../lab/README.md#changes-to-droiddecks-own-background-work) takes less of the game's cores than in [Zero 10](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-10), which in the separate app
is the same as [Zero 09](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-09). Neuron+ in these five costs [half as much
in fast camera turns](../../measurements/COST.md#fast-camera-turns) as the one in [Zero 08](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-08), which is [Zero 07](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-07)
on a newer DroidDeck. All seven [jitter many more games](../../measurements/JITTER_REACH.md) than
[Zero 06](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-06). These eight have a
[jitter-aware accumulator](../../TEMPORAL.md) that keeps more detail in motion than the first one
in [Zero 05](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-05). [Zero 04](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-04)
and [Zero 03](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-03), with the older temporal stages, remain available for
comparison. All share one package and have different report IDs. Android does not
install an older one over a newer one: remove DroidDeck Zero first, with its data.

## Install and check

1. Install the APK in the primary Android profile. No root, ADB, game or
   Steam sign-in is needed for the checks. **DroidDeck Zero** has its own
   library and data, separate from regular DroidDeck. A matching signature
   allows an update over an earlier Zero build. Stop on a signature conflict.
2. With no game running, open **Zero Lab → Checks** from the app drawer.
   Confirm the version in the footer. Zero 13 shows
   **DroidDeck Zero 13 · DD cc7a51d /** and ten letters and digits, which the release page lists.
   Zero 12 shows **2943af0 / 8724d12cfd**, Zero 11 **2943af0 / ae2886f1c6**, Zero 10 **2943af0 / dc3e386afc**, Zero 09 **2943af0 / fff0b2f751**, Zero 08 **2943af0 / 36c007f7c8**, Zero 07 **0525a46 / 1c9469f982**, Zero 06 **0525a46 / 1678e78a69**, Zero 05 **0525a46 / d4d64b9df7**, Zero 04 **8283f43 / 0548cfd8c0**
   and Zero 03 **8283f43 / 1aa579ca31**.
3. Run the [individual checks](#individual-checks) first (Zero 04 and newer).
   They show approximate elapsed time including setup and
   cleanup. On a build without timings, note roughly how long
   each check takes. Run **Test NPU SR + Neuron+** if available. Otherwise
   include the device line. After a failure, **Copy test report** before
   the next test. If the app closes, stop and report the last button tapped.
4. On Android 9 (API 28) or newer, run **Test Grid Lite + ZeroFG on
   system GPU**, then **Test Grid Lite + ZeroFG on Turnip** if offered.
   Test drivers leave game settings unchanged. Switching drivers clears
   the Turnip result. On Android 8, skip both GPU checks even if listed.
5. Copy the report again before closing the app. Paste it with any manual timings
   in the [test thread](https://github.com/daniel-h-0/zerofg-neuron-plus/issues/1#issuecomment-7878419750).
   Nothing is sent automatically. The report includes the chip, Android
   API level, settings, checks, recent counters and any gameplay samples.
   It excludes game titles, screenshots and logs.

NPU checks require Android 13+, a supported v73 device or experimental
SM8850 / v81, and FastRPC access to an active DSP. Detection alone cannot
confirm execution. Zero never starts the DSP. A **Last SR step** on a
failed check identifies the last reported startup operation. The cause
can still be a later timeout, loader error or failed recovery.

## Individual checks

Run one at a time. Continue after a failed verdict while the app stays open.

| Button | What a pass verifies |
|---|---|
| **Test NPU SR only** | Six changing 720p → 1080p super-resolution outputs and their residual layout |
| **Test NPU SR features at 75%** | Six packed feature maps from 1440×810 inputs targeting 1920×1080. Each map is sampled at the center, corners and edge midpoints. |
| **Test Neuron+ 720p only** | Six 720p midpoints across both generation buffers |
| **Test Neuron+ 1080p only** | Six 1080p midpoints across both generation buffers |

The 75% check builds the fractional Lite graph and samples 4,608 of
9,331,200 feature bytes per response. It stops before GPU reconstruction.
A device can pass the fixed 720p check and fail the fractional check.

Only **Test NPU SR + Neuron+** runs both workers together. It combines
the 720p SR correction with a synthetic base on the CPU, then checks
six 1080p Neuron+ pairs at ×2. No 720p generation worker is required.

The GPU checks use 720p → 1080p Grid Lite and ZeroFG ×2. Use a game
to check the compositor, other ratios, Grid Full, Neuron+ fitting and
×3 or ×4 pacing. Reports list each result, including skipped checks.
Results last until cleared or the app restarts.

## Next steps

- For motion, pacing and frame delivery, use the [gameplay comparison](../TESTING.md).
  A compute check cannot establish what reached the screen.
- Zero 04 added [new profiles and optional Neuron+ fitting](../README.md#development-profiles).
  Zero 05 (version code 26) adds the accumulator and starts at sharpening 0.20.
  Zero 06 (version code 27) keeps more detail in motion.
  Zero 07 (version code 28) jitters many more games.
  Zero 08 (version code 29) moves to DroidDeck `2943af0`.
  Zero 09 (version code 30) makes Neuron+ fit in a frame when the camera turns fast.
  Zero 10 (version code 31) changes nothing in this app. Its overlay no longer turns itself off.
  Zero 11 (version code 32) lists the library more gently during play and stops DroidDeck's launch script from searching all processes every two seconds.
  Zero 12 (version code 33) lists the library again on the cores games leave free, in seconds to two minutes on our Thor instead of 6 to 8.5.
  Zero 13 (version code 34) moves to DroidDeck `cc7a51d` (0.9.0). DroidDeck's setup work every five minutes waits for the game to end. The library search is DroidDeck's own again: the SD card on the cores games leave free, the internal storage at low priority on any core.
  Profiles you saved keep their values.
  Use each APK with its own frontend export. For an older build, see the
  [Zero 02 archive](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-02).
- To remove Zero, back up its saves and uninstall **DroidDeck Zero**
  (`com.droiddeck.launcher.zero`). Both icons belong to that package.
  Leave regular DroidDeck installed.
