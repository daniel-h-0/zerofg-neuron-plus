#!/usr/bin/env bash
# Rebuild the side-by-side Android app. No device, network fetch, install or publication.
set -euo pipefail
umask 077
engine_args=()
if [[ ${1:-} == --foreground-trial ]]; then
    engine_args+=(--foreground-trial)
    shift
fi
reconstruction=false
trial_args=()
if [[ ${1:-} == --merlin-trial || ${1:-} == --kestrel-trial || ${1:-} == --lark-trial || ${1:-} == --smooth-trial || ${1:-} == --wren-trial || ${1:-} == --direction-trial || ${1:-} == --finch-trial || ${1:-} == --cove-trial || ${1:-} == --reef-trial || ${1:-} == --brake-trial || ${1:-} == --wake-trial || ${1:-} == --surf-trial || ${1:-} == --swell-trial || ${1:-} == --tide-trial || ${1:-} == --coast-trial || ${1:-} == --coast-recovery ]]; then
    if [[ ${1:-} == --coast-recovery ]];then trial_args+=(--recovery-only);fi
    if [[ $1 == --tide-trial ]];then trial_args+=(--tide);fi
    if [[ $1 == --merlin-trial ]];then trial_args+=(--merlin);fi
    if [[ $1 == --kestrel-trial ]];then trial_args+=(--kestrel);fi
    if [[ $1 == --lark-trial ]];then trial_args+=(--lark);fi
    if [[ $1 == --smooth-trial ]];then trial_args+=(--smooth);fi
    if [[ $1 == --wren-trial ]];then trial_args+=(--wren);fi
    if [[ $1 == --direction-trial ]];then trial_args+=(--direction);fi
    if [[ $1 == --finch-trial ]];then trial_args+=(--finch);fi
    if [[ $1 == --cove-trial ]];then trial_args+=(--cove);fi
    if [[ $1 == --reef-trial ]];then trial_args+=(--reef);fi
    if [[ $1 == --brake-trial ]];then trial_args+=(--brake);fi
    if [[ $1 == --wake-trial ]];then trial_args+=(--wake);fi
    if [[ $1 == --surf-trial ]];then trial_args+=(--surf);fi
    if [[ $1 == --swell-trial ]];then trial_args+=(--swell);fi
    reconstruction=true
    shift
    [[ ${1:-} == --native ]] || { echo 'Reconstruction trial is native-only.' >&2; exit 2; }
fi
if [[ $# != 2 || ($1 != --native && $1 != --signed) ]];then
    echo "usage: bash build_candidate.sh [--foreground-trial] [--coast-trial|--coast-recovery|--tide-trial|--swell-trial|--surf-trial|--merlin-trial|--kestrel-trial|--lark-trial|--smooth-trial|--wren-trial|--direction-trial|--finch-trial|--cove-trial|--reef-trial|--brake-trial|--wake-trial] --native|--signed NEW_OUTPUT_DIRECTORY" >&2
    exit 2
fi
: "${DROIDDECK:?local DroidDeck checkout}" "${ZEROFG:?local ZeroFG checkout}" "${STOCK_APK:?publisher APK}"
: "${ANDROID_HOME:?Android SDK}" "${HEXAGON_SDK_ROOT:?Hexagon SDK}" "${QAIRT_ROOT:?QAIRT SDK}"
if [[ $1 == --signed ]];then
    : "${KEY_STORE:?private signing keystore}" "${KEY_PASSWORD_FILE:?private signing password file}"
    test -f "$KEY_STORE" && test -f "$KEY_PASSWORD_FILE" || exit 2
fi
here=$(cd "$(dirname "$0")" && pwd)
suite="$here/zerosr/suite"
app="$here/zerosr/app"
abi="$here/droiddeck/compare_lib.py"
export HEX="$HEXAGON_SDK_ROOT" SDK="$QAIRT_ROOT"
export ANDROID_NDK_HOME="$ANDROID_HOME/ndk/28.2.13676358"
export ZERO_OWNER_NDK="$ANDROID_HOME/ndk/30.0.16248370"
export PATH="$ANDROID_HOME/build-tools/35.0.0:$ANDROID_HOME/cmdline-tools/latest/bin:$PATH"
export PYTHONDONTWRITEBYTECODE=1
for exe in pwsh cmake git python3 tar; do command -v "$exe" >/dev/null;done
for path in "$DROIDDECK" "$ZEROFG" "$STOCK_APK" "$ANDROID_HOME" "$HEX" "$SDK" "$ZERO_OWNER_NDK" "$ANDROID_NDK_HOME";do
    [[ "$path" = /* && -e "$path" ]] || { echo 'Use existing absolute input paths.' >&2;exit 2; }
done
# Use the exact publisher commit and the same archive for patching the frontend.
pin=$(cd "$app" && python3 - "$STOCK_APK" <<'PY'
import sys
from pathlib import Path
from prepare import build_revision
print(build_revision(Path(sys.argv[1])))
PY
)
mkdir -- "$2"
out=$(cd "$2" && pwd)
export B="$out/staging" V="$out/phone" OLD="$out/base" KIT="$out/kit" OUT="$out/v81" PAYLOAD="$out/payload"
export MODEL="$here/htp_models/selftest_model.cpp"
export DROIDDECK_SOURCE_COMMIT="$pin" DROIDDECK_BUILD_TREE_STATE=clean GIT_CEILING_DIRECTORIES="$out"
unset GITHUB_ACTIONS GITHUB_HEAD_REF DROIDDECK_PR_NUMBER SGDB_API_KEY
mkdir -p "$OLD" "$B" "$PAYLOAD/ctx" "$V/dd" "$KIT/neuron_fg"
cp "$STOCK_APK" "$OLD/official.apk"
git --no-lazy-fetch --no-replace-objects -c core.autocrlf=false -C "$DROIDDECK" archive -o "$OLD/pinned.tar" "$pin"
tar xf "$OLD/pinned.tar" -C "$V/dd"
python3 "$abi" --from-apk "$OLD/official.apk" --out "$B/stock"
python3 "$here/prepare_engine.py" "${engine_args[@]}" "$out/engine"
bash "$out/engine/bench/resident/present/link/build_inline_checks.sh" "$B/neuron_fg"
# The Android owners retain the NDK used by the existing worker package.
# Use the same generated interface for v73 and v81.
(
    export ANDROID_NDK_HOME="$ZERO_OWNER_NDK"
    if [[ -n ${HEXAGON_HOST_LIBS:-} ]];then export LD_LIBRARY_PATH="$HEXAGON_HOST_LIBS";fi
    ARCHS="v73 v81" bash "$out/engine/integration/droiddeck-dev/build_workers.sh" "$out/workers"
)
mkdir "$KIT/npu_sr"
cp -R "$here/htp_models/"zerosr{15,20} "$KIT/npu_sr/"
for arch in v73 v81;do
    OUT="$out/$arch" bash "$suite/compile_sr.sh" "$arch" symmetric
done
for h in 720 1080;do
    dst="$KIT/neuron_fg/$h"
    mkdir -p "$dst" "$OUT/$h"
    cp "$out/workers/gen/$h/resident_stub.c" "$dst/"
    cp "$out/workers/gen/$h/resident_stub.c" "$OUT/$h/"
    cp "$out/workers/owner$h" "$KIT/neuron_fg/"
    cp "$out/workers/v73/$h/libresident_skel.so" "$dst/"
    cp "$out/workers/v81/$h/libresident_skel.so" "$OUT/$h/"
done
cp "$SDK"/lib/aarch64-android/{libQnnHtp,libQnnHtpV73Stub,libQnnSystem}.so "$PAYLOAD/"
cp "$SDK/lib/hexagon-v73/unsigned/libQnnHtpV73Skel.so" "$PAYLOAD/"
cp "$out/v73/"*_opt3.ctx "$PAYLOAD/ctx/"
python3 "$app/phone/components.py" "$B" --ndk "$ANDROID_NDK_HOME" --qairt "$SDK"
if "$reconstruction"; then
    trial="$here/zerosr/temporal_bench/coast_native.py"
    python3 "$trial" "$out" "${trial_args[@]}" --stage "$ANDROID_NDK_HOME/shader-tools/linux-x86_64"
    suite="$out/coast/zerosr/suite"
    app="$out/coast/zerosr/app"
fi
pwsh -NoProfile -NonInteractive -File "$suite/build_overlay.ps1" -FromExport -ZeroLab -BaseRevision "${pin:0:7}" \
    -DroidDeck "$DROIDDECK" -ZeroFG "$ZEROFG" -OutputRoot "$B" -Jobs "${JOBS:-4}" \
    -Reference "$B/stock/libdroiddeckwayland.so" -Runtime "$B/stock/libc++_shared.so"
pwsh -NoProfile -NonInteractive -File "$app/gpu/build_from_export.ps1" -NativeRoot "$B/native" -OutputRoot "$B/gpu"
(
    cd "$app"
    python3 - "$B" <<'PY'
import json, sys
from pathlib import Path
from prepare import verify_overlay, verify_pair, verify_probe
from phone.components import verify
out = Path(sys.argv[1])
m = json.loads((out/"native/build.json").read_text())
verify_overlay(m)
verify_pair(out/"native", m)
verify_probe(out, m)
verify(out, m["ndk"])
PY
)
if "$reconstruction"; then
    python3 "$trial" "$out" "${trial_args[@]}" --verify
fi
if [[ $1 == --signed ]];then
    python3 "$app/phone/build.py"
    name=$(cd "$app" && python3 -c 'from prepare import PHONE_APK; print(PHONE_APK)')
    python3 "$app/export_frontend.py" --output "$out/frontend" --apk "$B/$name" --base-apk "$OLD/official.apk" --dd-source "$DROIDDECK"
    (cd "$B" && sha256sum "$name" > "$name.sha256")
fi
echo "Candidate output in $out"
