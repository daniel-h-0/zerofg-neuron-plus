#!/system/bin/sh
# Read-only. Optional second argument is a readable v1 game phase ledger.
set -eu
count=${1:-31}
case "$count" in ''|*[!0-9]*) exit 2;; esac
[ "$count" -ge 2 ] && [ "$count" -le 600 ] || exit 2
layer() {
    dumpsys SurfaceFlinger --list | grep -E '^droiddeck_wayland_game#[0-9]+$'
}
name=$(layer)
[ "$(printf '%s\n' "$name" | wc -l)" -eq 1 ] || exit 3
echo NAME "$name"
source_sample() {
    [ -n "$1" ] || return 0
    [ -f "$1" ] && [ -r "$1" ] || exit 5
    # Read the live file once per attempt. od alone can read successive
    # lines across a producer update, even with a small byte limit.
    for attempt in 1 2 3; do
        data=$(dd if="$1" bs=384 count=1 2>/dev/null | od -An -v -tx1 | tr -d ' \n')
        [ "${#data}" -eq 768 ] || continue
        # seq_begin and seq_end are four bytes each at offsets 0 and 376.
        [ "${data:0:8}" = "${data:752:8}" ] || continue
        echo SOURCE "$data"
        return 0
    done
    exit 5
}
source_sample "${2:-}"
i=1
while [ "$i" -le "$count" ]; do
    echo MARK "$i"
    dumpsys SurfaceFlinger --latency "$name"
    i=$((i + 1))
    if [ "$i" -le "$count" ]; then sleep .5; fi
done
[ "$(layer)" = "$name" ] || exit 4
echo END
source_sample "${2:-}"
# The active native logger may still have the previous session's log open.
# Use monotonic timestamps to select whole worker batches on the host.
logcat -d -t 10000 -s DroidDeckWayland:I | grep -F 'ZeroFG Neuron+: LIVE t=' || true
