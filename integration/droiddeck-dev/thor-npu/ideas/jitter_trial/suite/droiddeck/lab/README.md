# Zero Lab 02 for DroidDeck 0.8.0085

This private test build opens from the usual DroidDeck icon, with its existing
library, Steam sign-in and game settings. The overlay runs inside DroidDeck
and has the same access to data. Keep your save backups and use a trusted ZIP.

## Requirements

- Rooted arm64 Android 11 or newer, primary Android user, ADB and Python 3.10+.
  For a phone without root use the separate **DroidDeck Zero** app instead.
- An exact DroidDeck APK match. The **8283f43** and **c83d4bc** releases have
  different checksums. Match the ZIP suffix to the commit in About. A matching
  version number alone is insufficient.
- A compatible Vulkan driver. The NPU options also need a working Hexagon v73
  runtime. The installer never activates the DSP.

## First install

1. Finish the game. Turn off any existing Lab build in **Updates → Lab builds**.
   Close DroidDeck, including paused tasks. Leave the installed app in place.
2. Extract the entire ZIP. Keep it for recovery. The APK inside contains a
   runtime without a launcher. Installing it by itself leaves the UI unchanged.
3. In the extracted directory, use the serial from `adb devices`. Authorize
   shell root access on the device. On Windows, `py` can replace `python`.
   If needed add `--adb PATH` to each installer command.

```sh
adb devices
python install.py status --serial SERIAL
python install.py install --serial SERIAL
```

4. Start DroidDeck normally. Allow 15 seconds for the first launch. Confirm
   **Zero Lab 02** and the commit in **Updates → Lab builds**. If you used
   wireless ADB, run `adb disconnect SERIAL` when finished.

## Update an existing Lab 02 runtime

Park the old overlay with the **old** ZIP, then use the **new** installer
from the new directory. These commands assume two sibling directories.

```sh
python ../old/install.py park --serial SERIAL
python install.py install --serial SERIAL --previous-bundle ../old
```

Skip the first command if `status` shows `next`, `active` and `starts` absent.
The installer checks both bundles, the installed runtime and its extracted
library, the base APK, and the idle state. Android checks the signature on
replacement. Only `com.droiddeck.zerolab.runtime.v2` is replaced. If the
runtime is already the one in your ZIP, use the normal install command.
Lab 01 uses a different package. Turn it off first and use a normal install.

Keep both ZIPs. To switch back, reverse the directories if the older ZIP
supports this update command. A saved Lab entry needs its matching runtime.
The local `rollback` receipts record package paths and hashes. Keep separate
save backups.

## Interrupted install or update

Keep DroidDeck closed. Run `python install.py status --serial SERIAL` from
the new ZIP. Compare `Runtime` with `apk` in each ZIP's `lab.json`.

If a park was interrupted and both slots are absent but `starts 1` or
`starts 2` remains, finish parking before you install. From the new ZIP,
run the command below. Omit `--previous-bundle ../old` if you were parking
the new build.

```sh
python install.py finish-park --serial SERIAL --previous-bundle ../old
```

This only moves the counter if the newest park directory matches the
installed runtime and DroidDeck build. Both ZIPs must target the same
DroidDeck build. Run `status` again.

- If the new runtime is installed or absent, run the normal install command
  without `--previous-bundle`. A matching staged or active overlay is
  verified in place. The installer leaves its launch counter alone.
- If the old runtime is still installed, park its overlay with the old ZIP
  if present. Once both slots and the counter are absent, retry the update.
- If files are invalid or belong to an unexpected build, keep the receipts
  and stop. Do not delete the counter or overwrite the slots.

## Test a game

- Open **Steam → Zero Lab → Checks** before starting a session. Choose
  **Test Grid Lite + ZeroFG on Turnip** or, on a supported device,
  **Test NPU SR + Neuron+**. The checks use a moving pattern. They do not
  select your game's driver or measure gameplay.
- Set the game to 1280 × 720, the output to 1920 × 1080 and the display to
  120 Hz. Turn off other frame limiters and any in-game upscaler for testing.
  Compare **Lite + GPU** with **60 → 120** on supported NPU hardware.
  The latter caps the source at 60 FPS and delays output by one source frame.
  Missed NPU generations leave only the real frame.
- Open **Frame Generation → Zero Lab** during play. Use **Profiles** to
  save and apply A and B. These slots and settings are global. A newly loaded
  Vulkan layer or a change of pipeline filters needs a game restart.
- Under **Checks**, tap **Measure 15 seconds**, close the menu and play.
  Sampling starts after five seconds. Repeat the same movement with B and
  compare the two results. The counters describe the app's output. Actual
  display presentation can differ.
- **DroidDeck** returns rendering to your usual settings. **Zero off** also
  suppresses generation. Both leave the Lab loaded.

## Recovery

After closing the game, choose **Updates → Lab builds → Turn off**.
If the frontend cannot start, close every DroidDeck task and run
`python install.py park --serial SERIAL` from the matching ZIP. This saves
the matching overlay outside the load path. Start DroidDeck normally.

The installer never stops DroidDeck or changes the installed DroidDeck APK.
A DroidDeck update invalidates the overlay. Wait for a matching build.
Do not clear data, uninstall or downgrade DroidDeck. The Lab's profiles and
assets stay in `files/zero-lab-02` inside its private data directory.
To retire Lab 02, turn it off and remove its saved entry before removing
**Zero Lab Runtime 02**. Leave the original DroidDeck app installed.
