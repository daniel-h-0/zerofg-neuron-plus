#!/system/bin/sh
# Run as shell from the verified private kit. No service, property or file changes.
set -eu
cd "$(dirname "$0")"
usage() { echo 'usage: sh run.sh 720|1080 prior|candidate [1..50 samples] [1..3 corner] [sequence|sequence-progressive]' >&2; exit 2; }
[ "$#" -ge 2 ] && [ "$#" -le 5 ] || usage
case "$1" in 720|1080) h=$1;; *) usage;; esac
case "$2" in prior|candidate) arm=$2;; *) usage;; esac
samples=${3:-7}
corner=${4:-1}
case "$samples" in [1-9]|[1-4][0-9]|50) ;; *) usage;; esac
case "$corner" in 1|2|3) ;; *) usage;; esac
sha256sum -c SHA256SUMS
if [ -r /proc/sys/kernel/printk_delay ];then
    [ "$(cat /proc/sys/kernel/printk_delay)" = 0 ] || { echo 'nonzero printk_delay, no test' >&2; exit 2; }
fi
dir="$PWD/$h/$arm"
[ -x "$dir/owner" ] && [ -x "$PWD/probe" ] && [ -f "$dir/libresident_skel.so" ] || usage
unset RESIDENT_PUBLISH
export LD_LIBRARY_PATH=/vendor/lib64
export ADSP_LIBRARY_PATH="$dir;/vendor/dsp/cdsp;/vendor/lib/rfsa/adsp;/dsp"
echo "start mode=70 height=$h arm=$arm workers=4 corner=$corner samples=$samples"
if [ "$#" = 5 ]; then
    case "$5" in sequence|sequence-progressive) ;; *) usage;; esac
    [ -f "$PWD/$h/sequence.gz" ] || usage
    grep -q "  $h/sequence[.]gz$" SHA256SUMS || usage
    exec "$PWD/probe" "$h" "$arm" "$dir/owner" "$samples" "$corner" "--$5" "$PWD/$h/sequence.gz"
fi
exec "$PWD/probe" "$h" "$arm" "$dir/owner" "$samples" "$corner" "$PWD/$h/yaw.gz" "$PWD/$h/strip.gz"
