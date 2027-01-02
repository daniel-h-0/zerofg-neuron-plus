#!/usr/bin/env bash
set -euo pipefail
what=$1; SDK=$2
case "$what" in
  run)
    arch=${THOR_SIM_ARCH:-v73}
    case "$arch" in v73|v75|v79|v81) ;; *) echo "unsupported simulator target: $arch" >&2; exit 2;; esac
    SO=$3; WD=$4; shift 4
    TIMING=()
    if [ "${1:-}" = --timing ]; then TIMING=(--timing); shift; fi
    # hexagon-sim links libncurses.so.5 (Ubuntu 24.04 has .so.6) and splits config paths at spaces: go through symlinks
    SHIM=$(mktemp -d); trap 'rm -rf "$SHIM"' EXIT
    ln -s /usr/lib/x86_64-linux-gnu/libncurses.so.6 "$SHIM/libncurses.so.5"
    export LD_LIBRARY_PATH="$SHIM${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
    ln -s "$SDK" "$SHIM/sdk"; ln -s "$WD" "$SHIM/wd"; ln -s "$SO" "$SHIM/frame_sim.so"
    SDK=$SHIM/sdk; WD=$SHIM/wd
    TOOLS=$(ls -d "$SDK"/tools/HEXAGON_Tools/*/Tools | head -n1); QURT=$SDK/rtos/qurt/compute$arch; ISS=$TOOLS/lib/iss
    cd "$WD"
    printf '%s\n%s\n' "$ISS/qtimer.so --csr_base=0xFC900000 --irq_p=3 --freq=19200000 --cnttid=1" "$ISS/l2vic.so 32 0xFC910000" > "$SHIM/q6ss.cfg"
    echo "$QURT/debugger/lnx64/qurt_model.so" > "$SHIM/osam.cfg"
    "$TOOLS/bin/hexagon-sim" -m"$arch" "${TIMING[@]}" ${THOR_SIM_EXTRA:-} --simulated_returnval --usefs "$WD" --pmu_statsfile "$SHIM/pmu_stats.txt" \
      --cosim_file "$SHIM/q6ss.cfg" --l2tcm_base 0xd800 --rtos "$SHIM/osam.cfg" "$QURT/sdksim_bin/runelf.pbn" -- \
      "$SDK/libs/run_main_on_hexagon/ship/hexagon_toolv19_$arch/run_main_on_hexagon_sim" -- "$SHIM/frame_sim.so" "$@"
    if [ -n "${THOR_SIM_PMU:-}" ]; then cp "$SHIM/pmu_stats.txt" "$THOR_SIM_PMU"; fi
    ;;
  *) echo "unknown: $what"; exit 2;;
esac
