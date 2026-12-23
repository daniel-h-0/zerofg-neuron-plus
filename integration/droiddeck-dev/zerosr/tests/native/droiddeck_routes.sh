#!/usr/bin/env bash
# Run against a pristine DroidDeck source tree: 0525a46, or 8283f43 for the older hooks.
# No SDK, device or network.
set -euo pipefail
ulimit -c 0
j=$(cd "$(dirname "$0")/.." && pwd)
link=$(cd "${ZERO_NEURON_LINK_DIR:-$j/../../zerofg/bench/resident/present/link}" && pwd)
stock=$(cd "${1:?supply a clean DroidDeck source tree}" && pwd)
tmp=$(mktemp -d)
trap 'rm -r -- "$tmp"' EXIT
cd "$tmp"
export GIT_CEILING_DIRECTORIES="$(dirname "$tmp")" CC="${CC:-gcc}"
for dir in tools/tests app/src/main/cpp/{adrenotools/include,shaders,waylandcomp}; do
    mkdir -p "$dir"
    cp -R "$stock/$dir/." "$dir/"
done
hooks=droiddeck-0525a46-jitter-sr.patch host=droiddeck-host-0525a46.patch
if ! git apply --check --no-index "$j/native_tests/$host" 2>/dev/null; then
    hooks=droiddeck-c83d4bc-jitter-sr.patch host=droiddeck-host.patch
fi
echo "hooks: $hooks"
git apply --no-index "$j/compositor/$hooks"
git apply --no-index "$j/native_tests/$host"
src=app/src/main/cpp/waylandcomp/src
cp "$j"/compositor/{*.h,framegen_neuron.cpp} "$j"/suite/droiddeck/{zero_child,zero_metrics}.h \
   "$j/npu_sr/zsr_npu_proto.h" "$j/jitter_shm.h" "$link/inline.h" "$src/"
printf '#pragma once\n#define ZERO_ROOT "/tmp/zero/"\n' > "$src/zero_app_config.h"
python3 -B "$j/native_tests/droiddeck_attachment.py" "$src"
# Fail if a required module or a Vulkan compiler check was skipped.
PYTHONPATH=tools/tests python3 -B - <<'PY'
import unittest
names = ('zero_routes', 'lsfg_npu_t2_refused', 'effects_source_cache',
         'effects_source_resolution', 'framegen_engine_stub', 'framegen_ring_lifetime',
         'queued_frames', 'vk_terminal_callers', 'vk_pending_completion')
suite = unittest.defaultTestLoader.loadTestsFromNames(['test_' + name for name in names])
result = unittest.TextTestRunner().run(suite)
raise SystemExit(int(not result.wasSuccessful() or bool(result.skipped)))
PY
