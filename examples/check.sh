#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
"${CXX:-g++}" -std=c++17 -O2 -Wall -Wextra -Werror pair.cpp -o "$tmp/pair"
"$tmp/pair" 43 4 "$tmp/demo"
for k in 1 2 3; do
    for kind in frame reference error; do
        test "$(wc -c < "$tmp/demo/$kind-$k.bmp")" -eq $((54+1280*720*3))
        grep -Fq "src='$kind-$k.bmp'" "$tmp/demo/index.html"
    done
done
# The midpoints differ only where the new path keeps the mask moving.
for m in 43 44; do
    "$tmp/pair" "$m" 2 "$tmp/cut$m" --cut > "$tmp/result$m"
    grep -Fq 'cut=1 separated=1' "$tmp/result$m"
done
cmp "$tmp/cut43/a.bmp" "$tmp/cut43/frame-1.bmp"
cmp "$tmp/cut43/reference-1.bmp" "$tmp/cut44/reference-1.bmp"
awk '/RGB MAE/{if (FNR == NR) a=$NF; else b=$NF} END{exit !(a>0 && b>0 && b<a)}' \
    "$tmp/result43" "$tmp/result44"
"$tmp/pair" 44 2 "$tmp/strong" --strong-cut > "$tmp/declined"
grep -Fq 'cut=1 separated=0' "$tmp/declined"
cmp "$tmp/strong/a.bmp" "$tmp/strong/frame-1.bmp"
# Two identical opaque frames must give identical RGB output in both phases.
LC_ALL=C awk 'BEGIN { for (i=0; i<1280*720; i++) printf "RGB%c",255 }' > "$tmp/a.rgba"
"$tmp/pair" 38 3 "$tmp/raw" "$tmp/a.rgba" "$tmp/a.rgba"
cmp "$tmp/raw/a.bmp" "$tmp/raw/frame-1.bmp"
cmp "$tmp/raw/a.bmp" "$tmp/raw/frame-2.bmp"
test ! -e "$tmp/raw/error-1.bmp"
reject() {
    if "$tmp/pair" "$@" 2>"$tmp/error"; then
        echo "Unexpected success with $*" >&2
        exit 1
    fi
    grep -q '^pair: ' "$tmp/error"
}
reject 44 2 "$tmp/bad" --invalid
reject 38 5 "$tmp/bad"
reject 23 2 "$tmp/bad"
reject 38 2 "$tmp/demo"
reject 38 2 "$tmp/bad" /dev/null "$tmp/a.rgba"
printf 'x' >> "$tmp/a.rgba"
reject 38 2 "$tmp/bad" "$tmp/a.rgba" "$tmp/a.rgba"
test ! -e "$tmp/bad"
echo "Pair example checks passed"
