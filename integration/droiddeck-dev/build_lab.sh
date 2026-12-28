#!/usr/bin/env bash
# Create a matched, signed Lab companion from a signed candidate. Never contacts a device.
set -euo pipefail
umask 077
[[ $# == 2 ]] || { echo "usage: bash build_lab.sh SIGNED_CANDIDATE_DIRECTORY NEW_OUTPUT_DIRECTORY" >&2;exit 2; }
: "${ANDROID_HOME:?Android SDK}" "${DROIDDECK:?local DroidDeck checkout}" "${ZEROFG:?local ZeroFG checkout}"
: "${KEY_STORE:?private signing keystore}" "${KEY_PASSWORD_FILE:?private signing password file}"
for input in "$ANDROID_HOME" "$DROIDDECK" "$ZEROFG" "$KEY_STORE" "$KEY_PASSWORD_FILE";do
    [[ "$input" = /* && -e "$input" ]] || { echo 'Use existing absolute input paths.' >&2;exit 2; }
done
here=$(cd "$(dirname "$0")" && pwd)
suite="$here/zerosr/suite"
candidate=$(cd "$1" && pwd)
app="$here/zerosr/app"
export PATH="$ANDROID_HOME/build-tools/35.0.0:$ANDROID_HOME/cmdline-tools/latest/bin:$PATH"
export PYTHONDONTWRITEBYTECODE=1
export B="$candidate/base"
name=$(cd "$app" && python3 -c 'from prepare import PHONE_APK; print(PHONE_APK)')
export ZERO_APK="$candidate/staging/$name"
# Check the fixed file only. Never use an input checksum list to select extra paths.
test -f "$B/official.apk" && test -f "$B/pinned.tar" && test -f "$ZERO_APK"
ZERO_SHA256=$(sha256sum "$ZERO_APK" | cut -d' ' -f1)
export ZERO_SHA256
[[ $(cat "$ZERO_APK.sha256") == "$ZERO_SHA256  $name" ]] || { echo "Signed APK checksum mismatch" >&2;exit 2; }
python3 "$app/export_frontend.py" --verify "$candidate/frontend" --apk "$ZERO_APK" --base-apk "$B/official.apk" --dd-source "$B/pinned.tar"
revision=$(cd "$app" && python3 -c 'import os; from pathlib import Path; from prepare import build_revision; print(build_revision(Path(os.environ["B"])/"official.apk"))')
pin=${revision:0:7}
mkdir -- "$2"
output=$(cd "$2" && pwd)
export Z="$output/staging" ZLAB="$output/overlay" DD="$output/overlay/dd" GIT_CEILING_DIRECTORIES="$output"
mkdir -p "$Z" "$DD"
# Export again from Git, then compare with the pinned phone archive before patching.
git --no-lazy-fetch --no-replace-objects -c core.autocrlf=false -C "$DROIDDECK" archive -o "$ZLAB/pinned.tar" \
    "$revision"
cmp "$B/pinned.tar" "$ZLAB/pinned.tar"
tar xf "$ZLAB/pinned.tar" -C "$DD"
cp -R "$candidate/staging/neuron_fg" "$Z/"
pwsh -NoProfile -NonInteractive -File "$suite/build_overlay.ps1" -FromExport -DroidDeckLab -BaseRevision "$pin" \
    -DroidDeck "$DROIDDECK" -ZeroFG "$ZEROFG" -OutputRoot "$Z" -Jobs "${JOBS:-4}" \
    -Reference "$candidate/staging/stock/libdroiddeckwayland.so" -Runtime "$candidate/staging/stock/libc++_shared.so"
python3 "$app/lab/build_lab.py"
python3 "$app/lab/bundle.py" "$Z"
python3 -m zipfile -e "$Z/Zero-Lab-02-$pin.zip" "$output/dist"
echo "Matched Lab companion in $output/dist"
