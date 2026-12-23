#!/system/bin/sh
# Run inside a fresh, private build_turnip.ps1 bundle with a driver/ copy.
set -eu
case "${1:-480}" in
    480)  w=480;  h=270 ;;
    960)  w=960;  h=540 ;;
    1280) w=1280; h=720 ;;
    *) echo 'choose width 480, 960 or 1280' >&2; exit 2 ;;
esac
api=${2:-legacy}
case "$api" in legacy|dynamic|static) ;; *) echo 'choose legacy, dynamic or static' >&2; exit 2 ;; esac
test -x ./render
test -r ./libVkLayer_thor_jitter_trial.so
test -r ./driver/libvulkan_freedreno.so
mkdir result
echo "renderer api=$api size=${w}x${h}"
export JITTER_HARNESS_DRIVER="$PWD/driver/"
export JITTER_TRIAL_STEP_ON=submit JITTER_TRIAL_LOG_EVERY=0 JITTER_TRIAL_PATTERN=rgss4
export JITTER_TRIAL_FLIP_Y=auto JITTER_TRIAL_CONFIG= JITTER_TRIAL_LOG= JITTER_TRIAL_PHASE_LOG=
if test "$api" = static; then export JITTER_TRIAL_ARM=1; fi
sha256sum driver/libvulkan_freedreno.so libVkLayer_thor_jitter_trial.so
for sign in normal flipped; do
    for mode in plain viewport spirv; do
        for layout in explicit reused; do
            if test "$mode" = plain && test "$layout" = reused; then continue; fi
            base="result/$sign-$mode-$layout"
            export JITTER_TRIAL_SHM="$PWD/$base.shm"
            export JITTER_TRIAL_MODE="$mode" JITTER_HARNESS_LAYER=
            if test "$mode" != plain; then
                export JITTER_HARNESS_LAYER="$PWD/libVkLayer_thor_jitter_trial.so"
            fi
            set -- --width "$w" --height "$h" --scene still --frames 5 --out "$base.rgba"
            if test "$api" = dynamic; then set -- "$@" --dynamic --viewport-count --submit2; fi
            if test "$api" = static && test "$layout" = explicit; then set -- "$@" --static-vp --secondary; fi
            if test "$sign" = flipped; then set -- "$@" --flip-y; fi
            if test "$layout" = reused; then set -- "$@" --reuse-vp; fi
            echo "$base"
            if ! ./render "$@" >"$base.log" 2>&1; then cat "$base.log"; exit 3; fi
            grep -E '^renderer driver=|ACTIVE mode=|^harness DONE' "$base.log"
            if test "$mode" != plain; then
                grep -q "ACTIVE mode=$mode" "$base.log" && test -s "$base.shm" || { cat "$base.log"; exit 4; }
            fi
            sha256sum "$base.rgba"
        done
    done
done
