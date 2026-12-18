# Android frontend

Use this directory to change the Zero menus, profiles, checks and session
hooks. Both hosts use the Kotlin files in `ui/`, `android/` and `core/`.
The host adapters are in `phone/` and `lab/`. The build applies
`android.patch` and the selected `host.patch` to a new DroidDeck source
directory. It leaves your checkout and the input APKs untouched.

## Build requirements

Use Linux or WSL with Git, Python 3.10+, JDK 17, Android SDK platform 34,
Build Tools 35.0.0 and the latest Android command-line tools. Set
`ANDROID_HOME` to the SDK. The Gradle build runs offline and needs a
populated Gradle 8.10.2 cache for DroidDeck. If your cache is outside
`~/.gradle`, set `GRADLE_USER_HOME`. Keep outputs on the Linux filesystem
in WSL. Use a new output directory each time.

`DD_REPO` may point to a normal DroidDeck Git checkout, a bare local
repository or a tar archive from `git archive`. The build reads the exact
commit recorded in [frontend.json](frontend.json), regardless of the
checked-out branch. Local edits to DroidDeck are excluded.

## Standalone app

Use the signed **DroidDeck Zero 03** APK for this source snapshot.
The SHA-256 is recorded as `apk` in [frontend.json](frontend.json).
The build checks the APK, signer, package and source revision, imports the
existing add-on pack pins and verifies the assets and native libraries in
the finished APK.

```sh
export ANDROID_HOME=/path/to/android-sdk
export DD_REPO=/path/to/DroidDeck
APK=/path/to/DroidDeck-Zero-03-arm64.apk OUT="$HOME/zero-03-work" bash rebuild.sh
```

The output is `$HOME/zero-03-work/dd/app/build/outputs/apk/release/app-release-unsigned.apk`.
For installation, sign a separate copy with a test key you control.
Android requires the existing signer's key for an in-place update.
Keep the signed release and its app data intact.

## Lab frontend

Use the matching stock DroidDeck APK and an extracted **Zero Lab 02** ZIP.
This path works without the standalone APK. It checks the publisher APK
digest, companion signature, runtime identity and payload before compiling
the Lab Kotlin and Java sources.

```sh
STOCK_APK=/path/to/DroidDeck.apk LAB_BUNDLE=/path/to/extracted-lab \
  OUT="$HOME/zero-lab-work" bash rebuild.sh --lab
```

This is a compile check. It does not produce a signed companion or an
installable overlay. For a ready-to-use Lab bundle, see the
[installer guide](lab/README.md). The companion's compositor uses a
different app data directory from the standalone version.

## Tests and changes

- Append `--prepare-only` to either command to inspect the patched
  `OUT/dd` tree before Gradle runs.
- Run `bash phone/test_phone.sh` for the Kotlin model and simulated
  device-routing checks using the same Gradle cache.
- The prepared tree includes the Compose tests from
  [ZeroControlsTest.kt](test/ZeroControlsTest.kt). They need the
  DroidDeck test dependencies and Robolectric Android jars.
- Keep the build output outside this repository. It contains runtime
  binaries and publisher assets. Changes to the compositor or workers
  need a new matching runtime.
