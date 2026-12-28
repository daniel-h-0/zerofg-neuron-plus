#!/usr/bin/env bash
# Run both packaged foreground fixtures on both QuRT simulators.
set -euo pipefail
if [[ $# -lt 1 || $# -gt 2 ]] || { [[ $# == 2 ]] && [[ $2 != --standalone && $2 != --motion ]]; }; then
    echo 'usage: bash check_foreground.sh STAGED_TRIAL [--standalone|--motion]' >&2
    exit 2
fi
here=$(cd "$(dirname "$0")" && pwd)
root=$(realpath -e -- "$1")
sdk=$(realpath -e -- "${HEXAGON_SDK_ROOT:?select the Hexagon SDK}")
variant=prepared
if [[ $# == 2 ]]; then variant=${2#--}; fi
(
    cd "$here"
    python3 -B - "$root" "$variant" <<'PY'
import json, sys
from pathlib import Path
from prepare_engine import verify_effective
verify_effective(Path(sys.argv[1]), json.loads(Path("EXPORT.json").read_bytes()), sys.argv[2], foreground=True)
PY
)
src="$root/bench/resident/adaptive"
if [[ -n ${HEXAGON_HOST_LIBS:-} ]]; then export LD_LIBRARY_PATH="$HEXAGON_HOST_LIBS"; fi
tools=("$sdk"/tools/HEXAGON_Tools/*/Tools)
bin=${HEXAGON_BIN:-${tools[0]}/bin}
export PATH="$bin:$PATH"
compiler="$bin/hexagon-clang++"
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
for arch in v73 v81; do
    qurt="$sdk/rtos/qurt/compute$arch"
    flags=(-m"$arch" -G0 -fpic -mhvx -mhvx-length=128B -D__V_DYNAMIC__ -fno-exceptions -fno-rtti
           -I"$qurt/include/qurt" -I"$qurt/include/posix" -I"$sdk/incs" -I"$sdk/incs/stddef")
    for height in 720 1080; do
        for name in check_evidence check_packed; do
            echo "Checking $variant $name $arch ${height}p"
            "$compiler" -std=c++17 -O3 -Wall -Wextra -Werror -DRESIDENT_HEIGHT="$height" \
                "${flags[@]}" -c "$src/$name.cpp" -o "$work/trial.o"
            "$compiler" -m"$arch" -G0 -fpic -shared -Wl,-Bsymbolic -o "$work/trial.so" -nodefaultlibs \
                "$work/trial.o" -Wl,-Bstatic -lc++ -lc++abi -lc_eh -lgcc -Wl,-Bdynamic
            THOR_SIM_ARCH="$arch" bash "$here/../../rpc/frame_sim.sh" run "$sdk" "$work/trial.so" "$work"
        done
    done
done
