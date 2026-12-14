#!/usr/bin/env bash
# Check the optional simulator comparison without an SDK or recordings.
set -euo pipefail
dir=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -f -- "$tmp/report" "$tmp/a" "$tmp/b" "$tmp/res"; rmdir "$tmp"' EXIT
bash -n "$dir/profile.sh"
exe="$tmp/report"
a="$tmp/a"; b="$tmp/b"; r="$tmp/res"
expect_failure() {
    local status=$1
    shift
    if "$exe" "$@" > "$r" 2>&1; then
        echo "unexpected comparison success" >&2
        exit 4
    else
        [[ $? = "$status" ]] || { cat "$r"; exit 5; }
    fi
}
for h in 720 1080; do
    "${CXX:-g++}" -Wpedantic -Wall -Wextra -Werror -std=c++17 -O2 \
        -DRESIDENT_HEIGHT="$h" "$dir/profile_compare.cpp" -o "$exe"
    size=$((h*h*16/9*4))
    expect_failure 2 "$a" "$b" 1 58
    for gap in 2 3 4; do
        > "$a"
        for mode in 58 59; do
            printf "%d 0 1 1 1 0\n" "$mode" >> "$a"
            head -c "$((size*(gap-1)))" /dev/zero >> "$a"
        done
        cp "$a" "$b"
        "$exe" "$a" "$b" "$gap" 58 59 > "$r"
        [[ $(grep -c "alpha_changed=0" "$r") == $((2*(gap-1))) ]]
        expect_failure 3 "$a" "$b" "$gap" 59 58
        # Distinguish one bad color from an alpha change at the very
        # last pixel of the last slot, then exercise framing failures.
        k=$(stat -c%s "$b")
        printf '\020\174\002\000' | dd of="$b" conv=notrunc bs=1 seek="$((k-4))" status=none
        expect_failure 1 "$a" "$b" "$gap" 58 59
        grep -q "phase=$((gap-1))/$gap rgb_changed=1 rgb_peak=124 x=$((h*16/9-1)) y=$((h-1)) .*rgb_ge16=1 alpha_changed=0" "$r"
        printf '\000\000\000\377' | dd of="$b" conv=notrunc bs=1 seek="$((k-4))" status=none
        expect_failure 1 "$a" "$b" "$gap" 58 59
        grep -q "rgb_changed=0 rgb_peak=0 x=-1 y=-1 .*alpha_changed=1" "$r"
        printf "!" >> "$b"
        expect_failure 3 "$a" "$b" "$gap" 58 59
        truncate -s "$((k-1))" "$b"
        expect_failure 3 "$a" "$b" "$gap" 58 59
        cp "$a" "$b"
        printf "1" | dd of="$b" conv=notrunc bs=1 seek=3 status=none
        expect_failure 1 "$a" "$b" "$gap" 58 59
    done
    echo "Worker comparison checks passed at ${h}p"
done
