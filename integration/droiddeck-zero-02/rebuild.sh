#!/usr/bin/env bash
# Rebuild just the DD frontend against the exact runtime in the private test release.
set -euo pipefail
: "${ANDROID_HOME:?Android SDK 34}" "${DD_REPO:?DroidDeck git repository}" "${APK:?path to Zero 02 APK}" "${OUT:?new output directory}"
ui=$(cd "$(dirname "$0")" && pwd)
pin=c83d4bcec255bae98a2754b84294507ee485f8cd
test "$(sha256sum "$APK" | cut -d' ' -f1)" = a20267728c8579fce70c97d176d58eb237532437df033eaa617cb6d7928fd73f
mkdir "$OUT"
mkdir "$OUT/dd"
git -C "$DD_REPO" archive "$pin" | tar xf - -C "$OUT/dd"
python3 - "$APK" "$OUT" <<'PY'
import sys,zipfile
from pathlib import Path
with zipfile.ZipFile(sys.argv[1]) as z:
    for name in z.namelist():
        if name.startswith(("assets/","lib/")) and not name.startswith("assets/dexopt/"):
            z.extract(name, Path(sys.argv[2])/"binary")
PY
cd "$OUT/dd"
git apply --no-index "$ui/android.patch"
cp "$ui/ui/"*.kt app/src/main/java/com/droiddeck/launcher/ui/
export DROIDDECK_SOURCE_COMMIT=$pin GITHUB_HEAD_REF="Zero Lab 02"
unset GITHUB_ACTIONS DROIDDECK_PR_NUMBER SGDB_API_KEY
./gradlew --no-configuration-cache --max-workers=5 -PskipRust=true :app:assembleRelease \
    -x lintVitalRelease -x buildVkBridgeServer -x verifyRuntimeInputs
echo "Sign app/build/outputs/apk/release/app-release.apk with a test key you control before installing."
