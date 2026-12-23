#!/bin/sh
# regen.sh SHADER_TOOLS TMP: rebuild the embedded accumulator shaders after an edit.
set -eu; cd "$(dirname "$0")/../tests/resolve"; set -- "$1" "$2" $(cd ../../compositor && ls jsr_acc*.frag jsr_acc*.vert)
t=$1 o=$2; shift 2; for f; do set -- "$@" --update "$f"; shift; done
python3 check.py "$o" --tools "$t" "$@"
