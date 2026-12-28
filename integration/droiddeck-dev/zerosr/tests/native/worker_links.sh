#!/system/bin/sh
# Run on a trusted local unpack of the signed arm64 libraries, as shell.
# Ask bionic for its dependency graph. Do not start a game or DSP process.
set -eu
if [ "$#" -ne 1 ]; then
    echo 'usage: sh worker_links.sh DIRECTORY_WITH_ARM64_LIBRARIES' >&2
    exit 2
fi
dir=$(cd "$1" && pwd -P) || exit 2
case "$dir" in *:*) echo 'colon in package directory' >&2; exit 2;; esac
linker=/system/bin/linker64
if ! "$linker" --help 2>&1 | grep -q -- '--list'; then
    echo 'No --list capability on this Android linker' >&2
    exit 2
fi
for name in libzero720.so libzero1080.so libzerosr.so; do
    [ -f "$dir/$name" ] && [ ! -L "$dir/$name" ] || {
        echo "Missing regular worker $name" >&2
        exit 2
    }
done
failure=0
for variant in system vendor app; do
    case "$variant" in
        system) ld="$dir:/system/lib64:/vendor/lib64" ;;
        vendor) ld="$dir:/vendor/lib64:/system/lib64" ;;
        app) ld="$dir" ;;
    esac
    for name in libzero720.so libzero1080.so libzerosr.so libQnnSystem.so \
                libQnnHtp.so libQnnHtpV73Stub.so libQnnHtpV81Stub.so; do
        if [ ! -f "$dir/$name" ] || [ -L "$dir/$name" ]; then
            echo "$variant $name absent"
            continue
        fi
        echo "$variant $name begin"
        rc=0
        env -i PATH=/system/bin:/vendor/bin ANDROID_ROOT=/system ANDROID_DATA=/data \
            ANDROID_ART_ROOT=/apex/com.android.art LD_LIBRARY_PATH="$ld" \
            "$linker" --list "$dir/$name" 2>&1 || rc=$?
        echo "$variant $name exit $rc"
        if [ "$variant" = system ] && [ "$rc" != 0 ]; then failure=1; fi
    done
done
exit "$failure"
