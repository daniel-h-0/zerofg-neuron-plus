# Shared by the standalone resident worker and adaptive simulator builds.
# The caller sets sdk to the selected SDK root before sourcing this file.
arch=${RESIDENT_ARCH:-v73}
case "$arch" in v73|v81) ;; *) echo "unsupported RESIDENT_ARCH: $arch" >&2; exit 2;; esac
tools=("$sdk"/tools/HEXAGON_Tools/*/Tools)
bin=${HEXAGON_BIN:-${tools[0]}/bin}
cxx="$bin/hexagon-clang++"
qurt="$sdk/rtos/qurt/compute$arch"
if [[ ! -x "$cxx" || ! -d "$qurt/include" ]]; then
    echo "Expected $cxx and QuRT headers for $arch. Check HEXAGON_BIN and the SDK root." >&2
    exit 2
fi
export PATH="$bin:$PATH"
