#!/usr/bin/env bash
# The optional exporter needs a Vulkan device (software works).
set -euo pipefail
clip=${1:?usage: bash check_clip.sh path/to/neuron_clip [--validate]}
shift
tmp=$(mktemp -d)
trap 'rm -f -- "$tmp/small" "$tmp/long" "$tmp/invalid" "$tmp/prev" && rmdir -- "$tmp"' EXIT

reject() {
    if "$clip" "$@"; then
        echo "unexpected success: $*" >&2
        exit 1
    fi
}
reject 480 hud "$tmp/invalid"
for bad in --pairs=0 --pairs=1.5 --pairs=1025 --hfov=0 --hfov=180 --hfov=nan seed=nan x=bad unknown=1 cut=1 span=2; do
    reject 720 repeat "$tmp/invalid" "$bad"
done
reject 720 repeat "$tmp/invalid" seed=1 seed=1
reject 720 repeat "$tmp/invalid" --hfov=40 --hfov=120
test ! -e "$tmp/invalid"
echo keep > "$tmp/prev"
reject 720 repeat "$tmp/prev"
test "$(cat "$tmp/prev")" = keep

for h in 720 1080; do
    size=$((h*16/9*h*4))
    "$clip" "$h" repeat "$tmp/small" seed=1 --pairs=1 "$@"
    "$clip" "$h" repeat "$tmp/long" seed=1 --pairs=2 "$@"
    test "$(wc -c < "$tmp/small")" -eq "$((size*3))"
    test "$(wc -c < "$tmp/long")" -eq "$((size*5))"
    cmp -n "$((size*3))" "$tmp/small" "$tmp/long"
    rm -- "$tmp/long"
    "$clip" "$h" repeat "$tmp/long" seed=1 --hfov=135 --pairs=1 "$@"
    test "$(wc -c < "$tmp/long")" -eq "$((size*3))"
    if cmp -s "$tmp/small" "$tmp/long"; then
        echo "projection override did not affect the image" >&2
        exit 1
    fi
    rm -- "$tmp/small" "$tmp/long"
done
echo "Continuous RGBA8 export and invalid-input checks passed"
