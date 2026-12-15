#!/usr/bin/env bash
# Offline smoke tests of independent presenter patches. Leave the checkout alone.
set -euo pipefail
if [[ $# -lt 1 || $# -gt 2 ]]; then
  echo "usage: bash verify_patches.sh ZEROFG_SOURCE [clock|order|both]" >&2
  exit 2
fi
source_dir=$(cd "$1" && pwd)
kit=$(cd "$(dirname "$0")" && pwd)
which=${2:-both}
case "$which" in clock|order|both) ;; *) echo "unknown selection" >&2; exit 2;; esac
work=$(mktemp -d)
cleanup() {
  rm -f "$work"/host/presenter/zerofg_{independent_presenter.cc,main_surface_egress.cc,main_surface_egress.h}
  rmdir "$work/host/presenter" "$work/host" "$work"
}
trap cleanup EXIT
mkdir -p "$work/host/presenter"
for file in zerofg_independent_presenter.cc zerofg_main_surface_egress.cc zerofg_main_surface_egress.h; do
  sed 's/\r$//' "$source_dir/host/presenter/$file" > "$work/host/presenter/$file"
done
if [[ "$which" != order ]]; then
  if ! grep -q 'bool MfgOneRefreshPerOutput() const' "$work/host/presenter/zerofg_independent_presenter.cc" ||
     ! grep -q 'DECLARE_bool(zerofg_mfg_tick_retire)' "$source_dir/host/presenter/zerofg_config.h"; then
    echo "Clock trim needs the one-output-per-refresh test and tick retirement. Use the 1.3 release or test order alone." >&2
    exit 2
  fi
  (cd "$work" && git apply --check "$kit/trim.patch" && git apply "$kit/trim.patch")
  bash "$kit/check_clock.sh" "$work"
fi
if [[ "$which" != clock ]]; then
  (cd "$work" && git apply --check "$kit/sibling.patch" && git apply "$kit/sibling.patch")
  bash "$kit/check_siblings.sh" "$work"
fi
