#!/usr/bin/env bash
# Run against a pristine DroidDeck source tree: cc7a51d, 2943af0, 0525a46 or 8283f43. The hooks that fit are used.
# No SDK, device or network.
set -euo pipefail
ulimit -c 0
j=$(cd "$(dirname "$0")/../.." && pwd)
link=$(cd "${ZERO_NEURON_LINK_DIR:-$j/../zerofg/bench/resident/present/link}" && pwd)
stock=$(cd "${1:?supply a clean DroidDeck source tree}" && pwd)
tmp=$(mktemp -d)
trap 'rm -r -- "$tmp"' EXIT
cd "$tmp"
export GIT_CEILING_DIRECTORIES="$(dirname "$tmp")" CC="${CC:-gcc}"
for dir in tools/tests app/src/main/cpp/{adrenotools/include,shaders,waylandcomp}; do
    mkdir -p "$dir"
    cp -R "$stock/$dir/." "$dir/"
done
hooks=droiddeck-c83d4bc-jitter-sr.patch host=droiddeck-host.patch hold=()
for base in cc7a51d 2943af0 0525a46; do
    if git apply --check --no-index "$j/compositor/droiddeck-$base-jitter-sr.patch" 2>/dev/null; then
        hooks=droiddeck-$base-jitter-sr.patch host=droiddeck-host-$base.patch
        break
    fi
done
# DroidDeck pauses a multiplier that a fast game does not need, since 2943af0.
[[ ! -f tools/tests/test_framegen_hold.py ]] || hold=(framegen_hold)
echo "hooks: $hooks"
git apply --no-index "$j/compositor/$hooks"
git apply --no-index "$j/tests/native/$host"
src=app/src/main/cpp/waylandcomp/src
cp "$j"/compositor/{*.h,framegen_neuron.cpp} "$j"/app/{zero_child,zero_metrics}.h \
   "$j/npu_sr/zsr_npu_proto.h" "$j/layer/jitter_shm.h" "$link/inline.h" "$src/"
printf '#pragma once\n#define ZERO_ROOT "/tmp/zero/"\n' > "$src/zero_app_config.h"
python3 -B "$j/tests/native/droiddeck_attachment.py" "$src"
# Fail if a required module or a Vulkan compiler check was skipped.
PYTHONPATH=tools/tests python3 -B - "${hold[@]}" <<'PY'
import sys
import unittest
names = ('zero_routes', 'lsfg_npu_t2_refused', 'effects_source_cache',
         'effects_source_resolution', 'framegen_engine_stub', 'framegen_ring_lifetime',
         'queued_frames', 'vk_terminal_callers', 'vk_pending_completion', *sys.argv[1:])
suite = unittest.defaultTestLoader.loadTestsFromNames(['test_' + name for name in names])
result = unittest.TextTestRunner().run(suite)
raise SystemExit(int(not result.wasSuccessful() or bool(result.skipped)))
PY
