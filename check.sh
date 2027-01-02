#!/usr/bin/env bash
# Linux host tests, no SDK, drivers or input files required.
set -euo pipefail
cd "$(dirname "$0")"
src=bench/resident
out=$(mktemp -d)
trap 'rm -rf -- "$out"' EXIT
unset RESIDENT_CROP RESIDENT_DETAIL RESIDENT_FRAME
run() {
    local height=$1 name=$2
    shift 2
    echo "Checking $name at ${height}p"
    "${CXX:-g++}" -std=c++17 -O2 -Wall -Wextra -Werror -DRESIDENT_HEIGHT="$height" \
        "$src/$name.cpp" -o "$out/test"
    "$out/test" "$@"
}
run 720 present/link/test
run 720 present/link/test_interval
run 720 adaptive/check
bash "$src/adaptive/check_profile.sh"
mkdir "$out/capture"
run 720 adaptive/check_capture "$out/capture"
for height in 720 1080; do
    run "$height" adaptive/check_search
    run "$height" adaptive/check_sheets
    run "$height" adaptive/check_view
    run "$height" adaptive/check_bank
    run "$height" adaptive/check_change
    run "$height" adaptive/check_junction
    run "$height" adaptive/check_mesh
    run "$height" adaptive/check_scroll
    run "$height" adaptive/check_translation
    run "$height" adaptive/check_bands
    run "$height" adaptive/check_clock
    run "$height" adaptive/check_substep
    run "$height" adaptive/check_remaining
    run "$height" adaptive/check_foreground
    run "$height" adaptive/check_lattice
    run "$height" adaptive/check_evidence
    run "$height" adaptive/check_stencil
    run "$height" adaptive/check_hud_memory
done
