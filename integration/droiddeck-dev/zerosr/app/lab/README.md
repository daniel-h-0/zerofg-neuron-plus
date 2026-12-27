# Zero Lab 02 for DroidDeck

Use this test overlay to keep your regular DroidDeck library, Steam
sign-in and game settings. It runs inside DroidDeck and has the same
access to data. Back up saves and use a trusted ZIP. For a phone without
root, install the separate **DroidDeck Zero** app instead.

## Requirements

- Rooted arm64 Android 11 or newer, primary Android user, ADB and Python 3.10+.
- An exact DroidDeck APK match. The builds **5e3228a**, **cc7a51d**, **2943af0**, **0525a46**, **8283f43** and **c83d4bc**
  have different checksums. Match the ZIP suffix to the commit in About.
  A matching version number alone is insufficient.
- The development builder also accepts the publisher-signed LSFG 4 branch
  at `5e3228a`. Use the matching overlay and retain the branch's Tier 1
  mode and display view cleanup. A Zero 13 release ZIP cannot target it.
- The ZIP of [Zero 13](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-13) is for **cc7a51d**, a preview after DroidDeck 0.9.0. Those of
  Zero 08 to 12 are for **2943af0**, those of Zero 05 to 07
  are for **0525a46**. All have the temporal accumulator. Zero 04's ZIP is for
  **8283f43** and predates it.
- Plain DroidDeck `0525a46` cannot start Bionic Proton games ("the wine server
  failed to run"). Its Labs fix that while they are on. Since `2943af0` DroidDeck has its own
  fix ([#4661](https://github.com/Droid-Deck/DroidDeck/pull/4661)) and needs none.
- A compatible Vulkan driver. NPU checks also need Android 13+, a supported
  v73 device or experimental SM8850 / v81, and app access to an active DSP.
  The installer never activates the DSP.

## First install

1. Finish the game. Turn off any other Lab build in **Updates → Lab builds**.
   Close DroidDeck, including paused tasks. Leave the installed app in place.
2. Extract the entire ZIP. Keep it for recovery. The APK inside contains a
   runtime without a launcher. Installing it by itself leaves the UI unchanged.
3. In the extracted directory, use the serial from `adb devices`. Authorize
   shell root access on the device. On Windows, `py` can replace `python3`.
   If needed add `--adb PATH` to each installer command.

```sh
adb devices
python3 install.py status --serial SERIAL
python3 install.py install --serial SERIAL
```

4. Start DroidDeck normally. Allow 15 seconds for the first launch. Confirm
   **Zero Lab 02** and the commit under **Updates → Lab builds → In use**.
   The installer’s `active` slot only tells you which files are on disk.
   On Android 14 or newer DroidDeck may report the Lab as paused at the first
   start. Close it and start it again.
   If the overlay did not load, see [Recovery](#recovery).
   Disconnect wireless ADB with `adb disconnect SERIAL` when finished.

## Update an existing Lab 02 runtime

Park the old overlay with the **old** ZIP, then use the **new** installer
from the new directory. These commands assume two sibling directories.

```sh
python3 ../old/install.py park --serial SERIAL
python3 install.py install --serial SERIAL --previous-bundle ../old
```

Skip the first command if `status` shows `next`, `active` and `starts` absent.
After a DroidDeck update the old ZIP's installer refuses to run. Start DroidDeck
once so it turns the old overlay off, close it, and run only the second command.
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

Keep DroidDeck closed. Run `python3 install.py status --serial SERIAL` from
the new ZIP. Compare `Runtime` with `apk` in each ZIP's `lab.json`.

If a park was interrupted and both slots are absent but `starts 1` or
`starts 2` remains, finish parking before you install. From the new ZIP,
run the command below. Omit `--previous-bundle ../old` if you were parking
the new build.

```sh
python3 install.py finish-park --serial SERIAL --previous-bundle ../old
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

## Check the runtime and compare settings

1. With the game closed, open **Steam → Zero Lab → Checks**. Run
   **Test Grid Lite + ZeroFG on system GPU**. Try the Turnip test if a
   driver is listed. The selection applies only to the test.
2. If NPU checks are available, run each worker separately, then
   **Test NPU SR + Neuron+**. A failed check leaves the others available.
   Use **Copy test report** after a failure and before closing DroidDeck.
   When shown, elapsed times include setup and cleanup. Test gameplay
   separately.
3. Try 1280×720 input, 1920×1080 output and 120 Hz. Disable other caps
   and in-game upscaling. Select **Lite + GPU** before launch. For live
   jitter or cap changes, use **Frames → Vulkan layer → Preload** before
   starting. Adding or removing the layer requires a restart.
4. Open **Frame generation → Zero Lab → Profiles** during play. Choose
   **This game** to override **General** when available. **Save A**
   and **Save B** are shared across games. Use **Apply A** or **Apply B**
   to recall a setup. After a successful pair check, compare **Lite + GPU**
   with **60 → 120**. The latter requests a 60 fps cap and buffers one
   source frame. A missed generation leaves the real frame.
5. In **Checks**, tap **Measure 15 seconds**, close the menu and play.
   Sampling starts after five seconds. Repeat the movement with B and
   compare **Latest** and **Previous**. The app counts output before
   display scanout.

**Profiles → DroidDeck** restores your usual rendering settings. **Zero off**
also suppresses generation. Both leave the overlay loaded.

## Changes to DroidDeck's own background work

These apply with every Zero stage off too, and need no setting.

- **Listing the library again.** When memory gets short, DroidDeck lists the
  whole game library again, SD card included. Since `cc7a51d` DroidDeck itself
  lists the card on the cores your **Game cores** setting leaves free, as the Lab
  of Zero 12 did, so this Lab no longer changes it. The first list of a session
  may use every core, and so may each one of the internal storage, which
  DroidDeck makes at low priority. The log names the cores of a card's list.
- **Launch script.** For a game left running by its launcher, such as Skyrim
  through SKSE, DroidDeck-Bionic searched all processes every two seconds. At
  the start of a session the Lab replaces that one function in the tool's
  `launch.sh`, if it knows the version. A game that is already running keeps the
  old script. The new function stays when the Lab is off. Installing
  DroidDeck-Bionic again puts the original back.
- **Setup work every five minutes.** In a session's first hour DroidDeck marks
  bundled Windows components as installed for every game, and sets up its
  compatibility tools, every five minutes: 4.4 seconds of work within three
  seconds. It means to wait while a game runs, but does not recognize games of
  DroidDeck-Bionic. The Lab corrects that check in two scripts, if it knows the
  version, when DroidDeck copies them at the start of a session. It also lets
  a session that has to be stopped by force save such a game's Windows registry
  first. Without the Lab, DroidDeck copies its own scripts back.

## Recovery

Close the game before changing Lab builds. Check **Updates → Lab builds**.

- **Paused after Android re-optimized DroidDeck** — while a device is idle on
  its charger, Android may compile DroidDeck again, in a way that loads
  DroidDeck's own classes before the Lab's. This installer compiles DroidDeck
  with Android's `speed` setting, which Android leaves alone. That takes about
  125 MB. If it happens anyway, close DroidDeck and run the install command
  again without `--previous-bundle`. **Restart** in Updates works too, but only
  until Android compiles DroidDeck the next time.
- **Zero suddenly has no effect, although Updates shows the Lab in use** — the
  same cause, up to Zero 12. DroidDeck builds before `cc7a51d` do not notice it:
  no ZeroSR, no Neuron+, none of the changes above, and no message. Restarting
  does not help. Move to a current release. To keep an older one, close
  DroidDeck and run
  `adb -s SERIAL shell cmd package compile -m speed -f com.droiddeck.launcher`.
- **DroidDeck did not start on it twice** — on the next launch DroidDeck
  turns the overlay off and keeps it in Updates. Stay on regular DroidDeck
  while investigating. Check that the installed runtime matches your ZIP
  before you choose **Use** on the kept entry.
  Up to Zero 09 this also happened without a fault. Some devices start
  often-used apps ahead of time, for example when you close or install
  another app. DroidDeck counted each such start as a failed one. Later
  versions take it back out of the count. Crashes still count.

To disable a loaded overlay, choose **Updates → Lab builds → Turn off**.
If the frontend cannot start, close every DroidDeck task and run
`python3 install.py park --serial SERIAL` from the matching ZIP. This saves
the matching overlay outside the load path. Start DroidDeck normally.

The installer never stops DroidDeck or changes the installed DroidDeck APK.
Each DroidDeck update, including one from its own updater, turns the overlay
off. Wait for a matching build.
Do not clear data, uninstall or downgrade DroidDeck. The Lab's profiles and
assets stay in `files/zero-lab-02` inside its private data directory.
To retire Lab 02, turn it off and remove its saved entry before removing
**Zero Lab Runtime 02**. Leave the original DroidDeck app installed.
