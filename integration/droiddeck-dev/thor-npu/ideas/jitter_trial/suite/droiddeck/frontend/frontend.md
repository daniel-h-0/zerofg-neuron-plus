# Rebuild the Android frontend offline

Run these commands in the **exported** `frontend/` directory containing
`frontend.json`, `frontend.py` and `rebuild.sh`. The workspace directory
with `rebuild.py` is the template. The standalone APK and Lab overlay
share `ui/`, `android/` and `core/`. Each host adds its own Kotlin files
and `host.patch` to the common `android.patch`.

## Inputs

Use Linux or WSL, Git, Python 3.10+, JDK 17, Android SDK platform 34,
Build Tools 35.0.0 and command-line tools under `cmdline-tools/latest`.
Put Java on `PATH`. For compilation, cache Gradle 8.10.2 and DroidDeck's
dependencies first. Set `GRADLE_USER_HOME` if the cache is outside
`~/.gradle`. Keep inputs and build outputs on the Linux filesystem.

```sh
export ANDROID_HOME=/path/to/android-sdk
export DD_REPO=/path/to/DroidDeck
```

`DD_REPO` can be a local checkout, bare repository or `git archive` tar
for the revision pinned in `frontend.json`. Local DroidDeck edits are
excluded. Each run needs a new `OUT` directory under an existing parent.
Keep it outside the repository. It will contain private runtime files.

## Standalone app

Use the **signed Zero 04 APK paired with this export**. The `apk` digest
in `frontend.json` must match. For a Zero 03 rebuild use the frontend in
the Zero 03 source ZIP. An export from current source is for DroidDeck `0525a46`.
For the released Zero 04, export it with the exporter in its source ZIP.

```sh
APK=/path/to/DroidDeck-Zero-04-arm64.apk OUT="$HOME/zero-04-work" bash rebuild.sh
```

The script checks the input digest, signer, package, revision and add-on
pack pins. It reuses the APK's runtime and compares the resulting native
libraries and assets, excluding the generated ART profiles. The output is
`$HOME/zero-04-work/dd/app/build/outputs/apk/release/app-release-unsigned.apk`.
Sign a separate copy for installation. Android requires the existing signer
for an in-place update.

## Lab compile check

Use the publisher APK matching `base` in `frontend.json` and an extracted
Zero Lab 02 ZIP for that exact publisher build. This check works without
the standalone APK.

```sh
STOCK_APK=/path/to/DroidDeck.apk LAB_BUNDLE=/path/to/extracted-lab \
  OUT="$HOME/zero-lab-work" bash rebuild.sh --lab
```

The script checks the publisher digest, companion signature and runtime
identity, then compiles the Lab Kotlin and Java sources. It creates no
installable overlay. The ZIP contains its own installer and recovery guide.

## Inspect and test

- Append `--prepare-only` to either command to check inputs and inspect
  `OUT/dd` without running Gradle. Use a fresh `OUT` for the full build.
- Run `bash phone/test_phone.sh` for the Kotlin model and nine simulated
  device configurations using the populated Gradle cache.
- The prepared tree includes the Compose tests from `test/ZeroControlsTest.kt`.
  They require the DroidDeck test dependencies and Robolectric Android jars.
- Changes to the compositor or workers require a new runtime and export.
