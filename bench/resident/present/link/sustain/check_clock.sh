#!/usr/bin/env bash
# Use the real period estimator from a patched presenter copy. Only its
# surrounding lifecycle and clock are supplied by the test.
set -euo pipefail
[[ $# == 1 ]] || { echo "expected patched build directory" >&2; exit 2; }
src=$(cd "$(dirname "$0")" && pwd)
unit="$1/host/presenter/zerofg_independent_presenter.cc"
test -s "$unit"
out=$(mktemp -d)
trap 'rm -f -- "$out/logic.inc" "$out/clock"; rmdir "$out"' EXIT
python3 - "$unit" "$out/logic.inc" <<'PY'
from pathlib import Path
import sys

text = Path(sys.argv[1]).read_text(encoding="utf-8")


def extract(start, stop):
    if text.count(start) != 1 or text.count(stop) != 1:
        raise ValueError(f"presenter changed near {start}")
    at = text.index(start)
    return text[at:text.index(stop, at)]


fields = extract("  static constexpr uint32_t kPhaseRecoveryWindow =",
                 "  uint64_t source_phase_confirmation_start_issue_ns =")
method = extract("  bool ObservePhaseRecovery(", "  bool ApplyPendingSourcePhaseReanchor(")
if "int phase_recovery_trim_streak" not in fields or "trim_due" not in method:
    raise ValueError("build with the clock patch first")
Path(sys.argv[2]).write_text(fields + "\n" + method, encoding="utf-8")
PY
"${CXX:-c++}" -std=c++20 -O2 -Wall -Wextra -Werror -I"$out" "$src/check_clock.cpp" -o "$out/clock"
"$out/clock"
