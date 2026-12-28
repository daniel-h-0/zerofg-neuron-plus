#!/bin/sh
# run_chain.sh BIN SEQDIR OUT [chain_replay arguments]: one replay in its own folder.
set -eu
bin=$(realpath "$1"); seq=$(realpath "$2"); mkdir -p "$(dirname "$3")"; out=$(realpath -m "$3"); shift 3
d=$(mktemp -d); trap 'rm -rf "$d"' EXIT; cd "$d"
VK_ICD_FILENAMES=${VK_ICD_FILENAMES:-/usr/share/vulkan/icd.d/nvidia_icd.json} "$bin" "$seq/in.rgba" "$seq/labels.txt" "$out" "$@" >"$out.log" ||
    { rm -f "$out"; exit 1; }   # a partial picture, or the last run's, must not be scored
