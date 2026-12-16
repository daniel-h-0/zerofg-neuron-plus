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
# A small foreground crosses two moving backgrounds. Generate the
# truth from the same renderer in both runs, after the estimator returns.
for m in 58 59; do
    "$tmp/pair" "$m" 2 "$tmp/fall$m" --crossing > "$tmp/tile$m"
    grep -Fq 'cut=0' "$tmp/tile$m"
    grep -Fq 'Central 32' "$tmp/fall$m/index.html"
done
for name in a b reference-1; do
    cmp "$tmp/fall58/$name.bmp" "$tmp/fall59/$name.bmp"
done
awk '/^tile 1\/2 .* severe / {e[++n]=$NF} END{exit !(n==2 && e[1]>2*e[2])}' \
    "$tmp/tile58" "$tmp/tile59"
"${CXX:-g++}" -std=c++17 -O2 -Wall -Wextra -Werror ../bench/resident/adaptive/crossing.cpp -o "$tmp/crossing"
"$tmp/crossing" --quick > "$tmp/crossing.csv"
awk -F, '
    NR==1 {if ($5!="severe58" || $6!="severe59") bad=1; next}
    NF!=13 || $5>6400 || $6>6400 || $3<2 || $4<1 || $4>=$3 {bad=1}
    {total+=$5-$6}
    END {exit bad || NR!=17 || total<=0}
' "$tmp/crossing.csv"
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
# Shift the same pair by every integer offset. The midpoint blend
# is translation invariant. Compare all phase bins, including 0 and 16.
"${CXX:-g++}" -std=c++17 -O2 -Wall -Wextra -Werror phase.cpp -o "$tmp/phase"
"$tmp/phase" --city 0 44 45 > "$tmp/city.csv" 2> "$tmp/summary"
test "$(wc -l < "$tmp/city.csv")" -eq 6145
grep -q '720p mode 0 .*phase 0 1.000x  phase 16 1.000x' "$tmp/summary"
awk -F, '
    NR>1 {
        if (seen[$2,$3,$4,$5]++ || $6<1 || $7<0) exit 1
        counts[$2,$5]+=$6
        sums[$2,$5]+=$7
    }
    END {
        for (i=0; i<32; i++) {
            if (counts[0,i]!=2*1152*592 || counts[44,i]!=counts[0,i] || counts[45,i]!=counts[0,i]) exit 1
            if ((sums[0,i]-sums[0,0])^2>0.01) exit 1
        }
        if (sums[45,0]>=sums[44,0] || sums[45,0]<=0) exit 1
    }' "$tmp/city.csv"
"$tmp/phase" "$tmp/a.rgba" "$tmp/a.rgba" "$tmp/a.rgba" 45 > /dev/null 2> "$tmp/ref"
grep -q 'MAE 0.0000 .*phase 0 n/a  phase 16 n/a' "$tmp/ref"
for mode in 23 -1 100 1e2; do
    if "$tmp/phase" --city "$mode" > /dev/null 2>&1; then exit 1; fi
done
if "$tmp/phase" --city 45 45 > /dev/null 2>&1; then exit 1; fi
printf 'x' >> "$tmp/a.rgba"
reject 38 2 "$tmp/bad" "$tmp/a.rgba" "$tmp/a.rgba"
if "$tmp/phase" "$tmp/a.rgba" "$tmp/a.rgba" "$tmp/a.rgba" 0 > /dev/null 2>&1; then exit 1; fi
test ! -e "$tmp/bad"
"${CXX:-g++}" -std=c++17 -O2 -Wall -Wextra -Werror rotate.cpp -o "$tmp/rotate"
"$tmp/rotate" --check
"$tmp/rotate" 720 "$tmp" 16 > /dev/null
"$tmp/rotate" --verify 720 "$tmp" 16 > /dev/null
test "$(wc -c < "$tmp/s1416")" -eq "$((33*1280*720*4))"
for bad in 16 13bad 18 -1; do
    if "$tmp/rotate" 720 "$tmp" "$bad" > /dev/null 2>&1; then exit 1; fi
done
# The first scanline in the second frame of the flat pan must be shifted by exactly nine pixels.
dd if="$tmp/s1416" of="$tmp/left" bs=4 skip=9 count=1271 status=none
dd if="$tmp/s1416" of="$tmp/right" bs=4 skip=$((1280*720)) count=1271 status=none
cmp "$tmp/left" "$tmp/right"
# Compare a short flat sequence with the camera extension disabled, enabled and superseded by the exact scroll.
"${CXX:-g++}" -std=c++17 -O2 -Wall -Wextra -Werror -pthread -ffp-contract=off footage.cpp -o "$tmp/footage"
head -c "$((5*1280*720*4))" "$tmp/s1416" > "$tmp/five"
"$tmp/footage" score 2 1 234 48 52 53 54 55 56 57 58 59 60 < "$tmp/five" > "$tmp/score"
awk -F, '
    NR==1 {if ($28!="changed" || $29!="scroll" || $30!="scroll_x" || $31!="scroll_y" || $32!="coats" || $33!="translation") bad=1; next}
    $8!=0 || $32!=0 || $33!=0 || ($4<=52 && ($28!=0 || $29!=0)) {bad=1}
    $4>=53 && ($23!=0 || $29!=1 || $30!=-9*$2 || $31!=0) {bad=1}
    END {exit bad || NR!=71}
' "$tmp/score"
# Keep the 62/63 mask check active on the local path. An exact pan
# should use the same shift and introduce no changed pixels at any phase,
# including when modes 64 through 68 change the projected renderer.
"$tmp/footage" score 2 1 234 62 63 64 65 66 67 68 < "$tmp/five" > "$tmp/local"
awk -F, '
    NR==1 {next}
    ($4!=62 && $4!=63 && $4!=64 && $4!=65 && $4!=66 && $4!=67 && $4!=68) || $5 || $8 || $23 || $28 || !$29 || $30!=-9*$2 || $31 {bad=1}
    {count[$4]++}
    END {exit bad || count[62]!=7 || count[63]!=7 || count[64]!=7 || count[65]!=7 || count[66]!=7 || count[67]!=7 || count[68]!=7}
' "$tmp/local"
{ head -c 3686400 "$tmp/five"; tail -c 3686400 "$tmp/five"; } > "$tmp/ends"
"$tmp/footage" generate 4 59 < "$tmp/ends" > "$tmp/frames"
"$tmp/footage" generate 4 60 < "$tmp/ends" > "$tmp/turn"
cmp "$tmp/frames" "$tmp/turn"
# One interval cannot establish acceleration. The clocked worker and
# ordinary worker must agree, including for the maximum valid duration.
"$tmp/footage" generate 4 68 < "$tmp/ends" > "$tmp/old"
"$tmp/footage" generate 4 69 < "$tmp/ends" > "$tmp/base"
cmp "$tmp/old" "$tmp/base"
printf '4294967295\n' > "$tmp/ns"
"$tmp/footage" clocked 4 69 "$tmp/ns" < "$tmp/ends" > "$tmp/clock" 2> "$tmp/log"
cmp "$tmp/base" "$tmp/clock"
grep -Eq '^0,4294967295,[01],[01],0$' "$tmp/log"
if "$tmp/footage" clocked 4 68 "$tmp/ns" < "$tmp/ends" > /dev/null 2>&1; then exit 1; fi
for bad in '' 0 -1 1x 4294967296 '1 2'; do
    printf '%s\n' "$bad" > "$tmp/ns"
    if "$tmp/footage" clocked 4 69 "$tmp/ns" < "$tmp/ends" > /dev/null 2>&1; then exit 1; fi
done
test "$(wc -c < "$tmp/frames")" -eq "$((3*1280*720*4))"
if "$tmp/footage" score 1 1 1 52 < "$tmp/ends" > /dev/null 2>&1; then exit 1; fi
printf 'x' >> "$tmp/s1416"
if "$tmp/rotate" --verify 720 "$tmp" 16 > /dev/null 2>&1; then exit 1; fi
# Keep the synthetic camera poses out of the worker. Check the two
# results for each requested timestamp, including a clear screen.
"${CXX:-g++}" -std=c++17 -O2 -Wall -Wextra -Werror -ffp-contract=off ../bench/resident/adaptive/oblique.cpp -o "$tmp/oblique"
"$tmp/oblique" --quick > "$tmp/turns"
if "$tmp/oblique" bad > /dev/null 2>&1; then exit 1; fi
awk -F, '
    NR==1 {if ($14!="rgb_sum" || $15!="region_sum") bad=1; next}
    NF!=15 || $7<1 || $7>=$6 {bad=1}
    $8==59 {before[$1,$7] = $14; next}
    $8!=60 || $9 || $12!=$5 || !(($1,$7) in before) {bad=1}
    {sum+=$14; base+=before[$1,$7]; delete before[$1,$7]}
    END {exit bad || NR!=19 || length(before) || sum>=base}
' "$tmp/turns"
echo "Pair, grid and camera example checks passed"
