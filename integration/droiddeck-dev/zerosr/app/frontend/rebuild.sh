#!/usr/bin/env bash
# Compile a private Android frontend with a pinned release runtime. No signing or device access.
set -euo pipefail
umask 077
: "${ANDROID_HOME:?Android SDK 34 with build-tools 35.0.0 and command line tools}"
: "${DD_REPO:?local DroidDeck git checkout or pinned git archive}" "${OUT:?new build directory}"
export PATH="$ANDROID_HOME/build-tools/35.0.0:$ANDROID_HOME/cmdline-tools/latest/bin:$PATH"
here=$(cd "$(dirname "$0")" && pwd)
args=(--dd-source "$DD_REPO" --out "$OUT")
if [[ "${1:-}" == --lab ]]; then
    shift
    args+=(--lab --stock-apk "${STOCK_APK:?publisher APK}" --lab-bundle "${LAB_BUNDLE:?extracted Zero Lab 02 ZIP}")
else
    args+=(--apk "${APK:?matching signed DroidDeck Zero standalone APK}")
fi
if [[ "${1:-}" == --prepare-only ]]; then args+=(--prepare-only); shift; fi
if (( $# )); then echo "usage: bash rebuild.sh [--lab] [--prepare-only]" >&2; exit 2; fi
exec python3 -B "$here/frontend.py" "${args[@]}"
