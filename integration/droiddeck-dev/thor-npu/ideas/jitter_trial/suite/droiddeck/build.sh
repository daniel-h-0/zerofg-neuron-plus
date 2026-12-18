#!/usr/bin/env bash
# Run under Linux with Java 17, Android SDK + Gradle caches and a private signing key.
set -euo pipefail
: "${LAB:?disposable build directory containing dd/}"
: "${B:?build inputs and output}"
: "${ANDROID_HOME:?Android SDK}"
: "${KIT:?qualified native suite}"
: "${PAYLOAD:?matching v73 runtime and ctx directory}"
: "${SDK:?QAIRT 2.52 SDK root containing QNN_NOTICE.txt and LICENSE.pdf}"
: "${KEY_STORE:?private PKCS12 file outside the source tree}"
: "${KEY_PASSWORD_FILE:?private password file}"
umask 077
SRC=$(cd "$(dirname "$0")" && pwd)
BT="$ANDROID_HOME/build-tools/35.0.0"
export DROIDDECK_SOURCE_COMMIT=c83d4bcec255bae98a2754b84294507ee485f8cd GITHUB_HEAD_REF="Zero Lab 01"
unset GITHUB_ACTIONS DROIDDECK_PR_NUMBER SGDB_API_KEY
"$BT/apksigner" verify "$B/official.apk"
python3 -B "$SRC/prepare.py" prepare "$LAB" "$B" "$KIT" "$PAYLOAD" "$SDK" \
    "$ANDROID_HOME/cmdline-tools/latest/bin/apkanalyzer"
cd "$LAB/dd"
# The publisher's runtime replaces the local runtime, bridge and store builds.
./gradlew --offline --no-configuration-cache --max-workers=5 -PskipRust=true \
    :app:assembleRelease -x lintVitalRelease -x buildVkBridgeServer -x verifyRuntimeInputs
result="$B/DroidDeck-Zero-01-arm64.apk"
"$BT/apksigner" sign --ks "$KEY_STORE" --ks-pass "file:$KEY_PASSWORD_FILE" \
    --v4-signing-enabled false --out "$result" app/build/outputs/apk/release/app-release.apk
"$BT/apksigner" verify --verbose --print-certs "$result"
"$BT/zipalign" -c 4 "$result"
python3 -B "$SRC/prepare.py" verify "$LAB" "$result"
