#!/bin/sh
# Build a host-only mode 70 comparator. Both heights are separate resident builds.
set -eu
if [ "$#" -ne 2 ]; then
    echo 'usage: sh build.sh ADAPTIVE_SOURCE OUTPUT_DIRECTORY' >&2
    exit 2
fi
mkdir "$2"
for h in 720 1080; do
    "${CXX:-c++}" -std=c++17 -O3 -ffp-contract=on -march=native -pthread -DRESIDENT_HEIGHT=$h \
        "$1/footage.cpp" -o "$2/worker-$h"
done
cp "$(dirname "$0")/driver.py" "$2/neuron"
chmod 700 "$2/neuron"
(cd "$2" && sha256sum neuron worker-720 worker-1080 > PRODUCTS.sha256)
