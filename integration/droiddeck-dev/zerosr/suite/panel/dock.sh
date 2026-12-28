#!/system/bin/sh
# Read only. Run inside a claimed diagnostic session. Use no shared scratch.
set -eu
case "$1" in
  mark)
    file=$2
    [ -f "$file" ] && [ ! -L "$file" ] || exit 3
    last() { tail -n 256 "$file" | grep '^S,' | tail -n 1; }
    read -r early rest </proc/uptime
    initial=$(last)
    [ -n "$initial" ] || exit 4
    i=0
    while [ "$i" -lt 16 ]; do
        sleep .01
        event=$(last)
        if [ -n "$event" ] && [ "$event" != "$initial" ]; then
            read -r late rest </proc/uptime
            printf '%s\n' "$early" "$initial" "$event" "$late"
            exit 0
        fi
        i=$((i+1))
    done
    exit 5
    ;;
  record)
    count=$2
    case "$count" in ''|*[!0-9]*) exit 2;; esac
    [ "$count" -ge 4 ] && [ "$count" -le 1200 ] || exit 2
    set -- /sys/class/power_supply/usb/current_now /sys/class/power_supply/usb/voltage_now \
        /sys/class/power_supply/battery/current_now /sys/class/power_supply/battery/voltage_now \
        /sys/class/power_supply/battery/capacity /sys/class/kgsl/kgsl-3d0/gpuclk
    for zone in 50 51 52 53 63 64 65 66 67 68 69 70; do
        set -- "$@" "/sys/class/thermal/thermal_zone$zone/temp"
    done
    i=0
    while [ "$i" -lt "$count" ]; do
        read -r line rest </proc/uptime
        for path do
            read -r value <"$path"
            line="$line $value"
        done
        read -r last rest </proc/uptime
        printf '%s %s\n' "$line" "$last"
        i=$((i+1))
        sleep .25
    done
    ;;
  *) exit 2;;
esac
