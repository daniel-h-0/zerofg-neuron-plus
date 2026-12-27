"""Stage or park a version-matched Zero Lab build. Never reinstall or stop DroidDeck."""
import argparse
from datetime import datetime, timezone
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys
import zipfile

BASE = "com.droiddeck.launcher"
COMMIT = "c83d4bcec255bae98a2754b84294507ee485f8cd"
BASE_SHA = "89aa776d6b1bfc0771185865aae0e4914e1edc10657af6fefc872a8f1ac3fb1c"
PREVIOUS = "8283f43c2b4d7b720fcc297f1aaa44441c1db517"
CURRENT = "cc7a51d9788b640994cb42225d4af02f3749cba1"
LSFG4 = "5e3228af77cc7fc44613ee531684f6df3db63348"
BASES = {BASE_SHA: COMMIT, "f59dee578df6c73144fdede1fc8e71c937f42872d1e663278d40b5f0b40c972e": PREVIOUS,
         "3a4a3dbbf0e28230649c72ed1fc0d6ae64817ec5989660f5c8b98a4a3e00e856": "0525a46d8eb4df9b10d03578eccd6841c9b34ed5",
         "23b97962a6f1a95e2c7eea43f3da980aa89772342af3ce81ce94e0ee19f39eba": "2943af017cfa683e311a07a18f1fa28de286c393",
         "8b418f74bd85bd3831c2a6bc11e83336816a74431d17bf405e24d382ffab632f": CURRENT,
         "6d94ecda58878fefec0093072427f6128aaba3cded2addd12c63342d3b005e0a": LSFG4}
RUNTIME = "com.droiddeck.zerolab.runtime.v2"
LABEL = "Zero Lab 02 @ c83d4bc"
FILENAME = "Zero-Lab-Runtime-02.apk"
HERE = Path(__file__).resolve().parent
# Bind a distributed installer to its specific runtime even if lab.json is replaced.
DISTRIBUTED_APK = None
DISTRIBUTED_BASE = None
DISTRIBUTED_CERTIFICATE = None


def check(ok, msg):
    if not ok:
        raise ValueError(msg)


def _verified_payload(folder):
    # Both bundles must be internally consistent. Only inputs() may choose the
    # destination. A previous bundle is evidence of a specific parked runtime.
    meta = json.loads((folder/"lab.json").read_text(encoding="utf8"))
    rev = BASES.get(meta["base"])
    check(rev and (meta["package"],meta["runtime"],meta["baseCommit"],meta["label"]) ==
          (BASE,RUNTIME,rev,"Zero Lab 02 @ "+rev[:7]), "Not a supported release")
    for key in ("apk","overlay","compositor","certificate"):
        check(re.fullmatch("[a-f0-9]{64}",meta[key]), "Malformed hash")
    path = folder/FILENAME
    check(hashlib.sha256(path.read_bytes()).hexdigest()==meta["apk"], "Runtime hash mismatch")
    with zipfile.ZipFile(path) as z:
        check(hashlib.sha256(z.read("assets/lab/overlay.apk")).hexdigest()==meta["overlay"], "Lab hash mismatch")
        check(hashlib.sha256(z.read("lib/arm64-v8a/libdroiddeckwayland.so")).hexdigest()==meta["compositor"],
              "Compositor hash mismatch")
    return meta


def inputs(folder):
    meta = _verified_payload(folder)
    if DISTRIBUTED_APK:
        check(meta["apk"] == DISTRIBUTED_APK and meta["base"] == DISTRIBUTED_BASE and
              meta["certificate"] == DISTRIBUTED_CERTIFICATE,
              "This installer is for another Zero Lab release")
    return meta


def prior_runtime(folder, destination):
    previous = _verified_payload(folder)
    check(previous["certificate"] == destination["certificate"],
          "Both runtime bundles must have the same signer")
    check(previous["apk"] != destination["apk"], "This is the same runtime. Omit --previous-bundle.")
    return previous


def command(adb, *args, script=None):
    result = subprocess.run([*adb,*args], input=script.encode("utf8") if script else None,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=600)
    reply = result.stdout.decode("utf8", "replace").replace("\r", "").strip()
    if result.returncode:
        raise ValueError(reply or f"ADB failed ({result.returncode})")
    return reply


def header(meta):
    revision = BASES[meta["base"]]
    return f"""set -eu
umask 077
die() {{ echo "$1" >&2; exit 1; }}
[ "$(id -u)" = 0 ] || die 'This host installer requires authorized root ADB shell access.'
[ "$(am get-current-user)" = 0 ] || die 'Use the primary Android user.'
[ "$(getprop ro.build.version.sdk)" -ge 30 ] || die 'Lab builds require Android 11 or newer.'
p={BASE}
r={RUNTIME}
want={meta["base"]}
commit={revision}
display='Zero Lab 02 @ {revision[:7]}'
payload={meta["apk"]}
overlay={meta["overlay"]}
compositor={meta["compositor"]}
""" + r'''
app=/data/user/0/$p
files=$app/files
lab=$files/lab
sha() { sha256sum "$1" | cut -d' ' -f1; }
apk=$(pm path "$p" | sed -n 's/^package://p' | head -1)
[ -f "$apk" ] || die "Install the supported DroidDeck first."
[ "$(sha "$apk")" = "$want" ] || die "This ZIP needs DroidDeck at $commit. Check the commit in About. No changes made."
[ "$(realpath "$files")" = "$files" ] || die "Unexpected app path"
uid=$(stat -c %u "$app")
[ "$uid" -ge 10000 ] && [ "$(stat -c %u "$files")" = "$uid" ] || die "Unexpected app ownership"
label=$(stat -c %C "$files")
[ -n "$label" ] && [ "$label" != "?" ] || die "Missing app SELinux label"
checkdir() {
    [ ! -L "$1" ] && [ -d "$1" ] && [ "$(stat -c %u "$1")" = "$uid" ] &&
    [ "$(stat -c %C "$1")" = "$label" ] || die "Unexpected directory $1"
}
present() { [ -e "$1" ] || [ -L "$1" ]; }
absent() { ! present "$1" || die "Already present: $1"; }
move_new() {
    absent "$2"
    mv -nT "$1" "$2"
    absent "$1"  # -n can skip a conflicting move with exit status zero.
}
if present "$lab"; then checkdir "$lab"; fi
owned_file() {
    [ ! -L "$1" ] && [ -f "$1" ] && [ "$(stat -c %u:%h:%C "$1")" = "$uid:1:$label" ]
}
# LabOverlay writes starts.toString() for attempts 1 and 2, without a newline.
valid_starts() {
    owned_file "$1" && [ "$(stat -c %s "$1")" = 1 ] && grep -qx '[12]' "$1"
}
manifest() {
    printf '{"label":"%s","baseCommit":"%s","baseApk":"%s","built":%s}\n' "$display" "$commit" "$apk" "$1"
}
check_overlay() {
    checkdir "$1"
    owned_file "$1/overlay.apk" && owned_file "$1/overlay.json" || die 'Invalid Lab files'
    [ "$(sha "$1/overlay.apk")" = "$overlay" ] || die 'Refusing to move a different build'
    # Both v2 installer formats use the same compact JSON, including a final newline.
    [ "$(stat -c %s "$1/overlay.json")" -le 4096 ] || die 'Invalid Lab metadata'
    built=$(sed -n 's/^.*"built":\([0-9][0-9]*\)}$/\1/p' "$1/overlay.json")
    case "$built" in ''|0*|*[!0-9]*) die 'Invalid Lab timestamp';; esac
    [ "${#built}" -le 10 ] || die 'Invalid Lab timestamp'
    expected=$(manifest "$built" | sha -)
    [ -n "$expected" ] && [ "$expected" = "$(sha "$1/overlay.json")" ] || die 'Different installation or Lab metadata'
    for path in "$1"/* "$1"/.[!.]* "$1"/..?*; do
        case "$path" in "$1/overlay.apk"|"$1/overlay.json") continue;; esac
        if present "$path"; then die 'Unexpected file inside Lab slot or archive'; fi
    done
}
no_transition() { absent "$lab/next.part"; absent "$lab/next.replaced"; }
select_slot() {
    no_transition
    if present "$lab/active"; then
        from=$lab/active; absent "$lab/next"
    elif present "$lab/next"; then
        from=$lab/next; absent "$lab/starts"
    else
        from=
    fi
}
idle() {
    activities=$(dumpsys activity activities)
    [ -n "$activities" ] || die "Cannot determine task state"
    if echo "$activities" | grep -F "$p/" | grep -q 'ActivityRecord{'; then
        die 'Close DroidDeck, including its paused tasks, and try again.'
    fi
    if pidof "$p" >/dev/null || ps -A -o NAME |grep -q "^$p:"; then
        die 'DroidDeck is still running. Close it first.'
    fi
}
# Android compiles often-used apps again while idle, from their profile and with an app image. The image brings the
# installed APK's classes into memory before DroidDeck can put the Lab's in front of them: the Lab stays "active", but
# DroidDeck runs its own code and compositor. Android leaves an app compiled with "speed" alone, and that has no image.
image() {
    for path in "$(dirname "$apk")"/oat/*/*.art; do
        if [ -e "$path" ]; then return 0; fi
    done
    return 1
}
compile() {
    cmd package compile -m speed "$@" "$p" | grep -q 'Success' || die 'Android could not compile DroidDeck'
    if image; then die 'Android kept its app image of DroidDeck, so the Lab would have no effect'; fi
}
carrier=$(pm path "$r" 2>/dev/null | sed -n 's/^package://p' | head -1)
check_runtime() {
    [ -f "$carrier" ] && [ "$(sha "$carrier")" = "$payload" ] || die 'Unexpected or missing Zero runtime'
    dir=$(dirname "$carrier")/lib/arm64
    [ "$(sha "$dir/libdroiddeckwayland.so")" = "$compositor" ] || die 'Runtime extraction failed'
    for exe in libzerocheck libzerogpucheck libzerosr libzero720 libzero1080; do [ -x "$dir/$exe.so" ] || die "Missing $exe"; done
}
'''


INVENTORY = r'''
echo "Base $apk"
echo "Base checksum $want"
echo "App directory $uid $label"
echo "Base compositor $(sha "$(dirname "$apk")/lib/arm64/libdroiddeckwayland.so")"
if [ -z "$carrier" ]; then echo "Runtime absent"; else echo "Runtime $(sha "$carrier")"; fi
if ! present "$lab/starts"; then echo "starts absent"
elif valid_starts "$lab/starts"; then echo "starts $(cat "$lab/starts")"
else echo "starts invalid"; fi
for part in next active; do
    if present "$lab/$part"; then
        checkdir "$lab/$part"
        if owned_file "$lab/$part/overlay.apk"; then echo "$part $(sha "$lab/$part/overlay.apk")"
        else echo "$part invalid"; fi
        if present "$lab/$part/starts"; then echo "$part/starts unexpected"; fi
    else echo "$part absent"; fi
done
for part in next.part next.replaced; do
    if present "$lab/$part"; then echo "$part present"; fi
done
if valid_starts "$lab/starts" && ! present "$lab/active" && ! present "$lab/next"; then
    echo "Start counter without a Lab slot. If park was interrupted, use finish-park."
fi
dumpsys package "$p"|grep -F 'status='|head -3
if image; then
    echo "Android compiled DroidDeck again, so a Lab has no effect. Close DroidDeck and run install."
fi
'''

CLEAR = r'''
idle
no_transition
absent "$lab/next"; absent "$lab/active"; absent "$lab/starts"
if [ -n "$carrier" ]; then check_runtime; fi
command -v unzip >/dev/null || die "Android unzip is unavailable"
'''

VERIFY_EXISTING = r'''
idle
check_runtime
select_slot
[ -n "$from" ] || die 'Lab changed. Run status again.'
check_overlay "$from"
if present "$lab/starts"; then valid_starts "$lab/starts" || die 'Invalid Lab start counter'; fi
if image; then
    compile -f
    echo "Matching Zero Lab already present in $from. DroidDeck compiled for it again."
else
    compile
    echo "Matching Zero Lab already present in $from. No files changed."
fi
'''

STAGE = CLEAR + r'''
check_runtime
attrs() {
    test ! -L "$1"
    chcon "$label" "$1"
    chmod "$2" "$1"
    chown "$uid:$uid" "$1"
    [ "$(stat -c %u:%g:%a:%C "$1")" = "$uid:$uid:$2:$label" ] || die 'Wrong file metadata'
}
if ! present "$lab"; then
    # Don't leave a root-owned Lab directory if setting app metadata is interrupted.
    tmp=$files/.zero-lab-$stamp-$$
    mkdir "$tmp"; attrs "$tmp" 700; move_new "$tmp" "$lab"
fi
checkdir "$lab"
tmp=$lab/.zero-$stamp-$$
absent "$tmp"
mkdir "$tmp"
unzip -p "$carrier" assets/lab/overlay.apk > "$tmp/overlay.apk"
[ "$(sha "$tmp/overlay.apk")" = "$overlay" ] || die 'Extracted overlay checksum mismatch'
manifest "$stamp" > "$tmp/overlay.json"
attrs "$tmp/overlay.apk" 400
attrs "$tmp/overlay.json" 600
attrs "$tmp" 700
idle
# No APK, profile or save is removed.
compile -f
[ "$(pm path "$p" | head -1)" = "package:$apk" ] || die 'DD changed during staging'
check_overlay "$tmp"
[ "$(pm path "$r" | head -1)" = "package:$carrier" ] || die 'Runtime changed during staging'
check_runtime
idle
no_transition
absent "$lab/active"; absent "$lab/next"; absent "$lab/starts"
move_new "$tmp" "$lab/next"
[ "$(sha "$lab/next/overlay.apk")" = "$overlay" ] || die 'Final hash mismatch'
echo "Zero Lab staged. Start DroidDeck normally."
'''

_PARK = r'''
idle
checkdir "$lab"
select_slot
counter() {
    valid_starts "$lab/starts" || die 'Invalid Lab start counter'
    printf '%s:%s' "$(stat -c %i:%Z "$lab/starts")" "$(cat "$lab/starts")"
}
marker=
if present "$lab/starts"; then marker=$(counter); fi
if [ "$finish" = 1 ]; then
    [ -z "$from" ] || die 'A Lab build is still present. Use park with its own ZIP.'
    check_runtime
    [ -n "$marker" ] || { echo 'No start counter to move.'; exit 0; }
    # Never search backwards for a convenient match past another parked version.
    newest=0
    for path in "$lab"/zero-parked-*; do
        present "$path" || continue
        date=${path##*/zero-parked-}
        case "$date" in ''|0*|*[!0-9]*) die 'Unknown park archive';; esac
        [ "${#date}" -le 10 ] || die 'Unknown park archive'
        if [ "$date" -gt "$newest" ]; then newest=$date; fi
    done
    [ "$newest" -gt 0 ] || die 'No parked Zero Lab build to verify'
    to=$lab/zero-parked-$newest
else
    if [ -z "$from" ]; then
        [ -z "$marker" ] || die 'No Lab slot. If park was interrupted, use finish-park.'
        echo 'No Lab build to park.'; exit 0
    fi
    to=$lab/zero-parked-$stamp
    idle
    check_overlay "$from"
    move_new "$from" "$to"
fi
if [ -n "$marker" ]; then
    idle
    no_transition
    absent "$lab/active"; absent "$lab/next"
    check_overlay "$to"
    [ "$(counter)" = "$marker" ] || die 'Lab start counter changed'
    if [ "$finish" = 1 ]; then
        [ "$(stat -c %Z "$lab/starts")" -le "$(stat -c %Z "$to")" ] || die 'Start counter is newer than the park'
    fi
    move_new "$lab/starts" "$to/starts"
fi
echo "Zero Lab parked. Open the installed DroidDeck normally."
'''

PARK = "finish=0\n" + _PARK
FINISH_PARK = "finish=1\n" + _PARK


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action",choices=("status","install","park","finish-park"))
    parser.add_argument("--adb",default="adb")
    parser.add_argument("--serial",required=True,help="An already-connected primary-user Android device")
    parser.add_argument("--bundle",type=Path,default=HERE)
    parser.add_argument("--backup",type=Path,default=HERE/"rollback")
    parser.add_argument("--previous-bundle",type=Path,
                        help="Extracted ZIP matching the installed v2 runtime for install or finish-park")
    args=parser.parse_args()
    check(not args.previous_bundle or args.action in ("install","finish-park"),
          "--previous-bundle is only for install or finish-park")
    adb=[args.adb,"-s",args.serial]
    meta=inputs(args.bundle)
    previous = prior_runtime(args.previous_bundle, meta) if args.previous_bundle else None
    if previous and args.action == "finish-park":
        check(previous["base"] == meta["base"], "Park recovery requires the same DroidDeck base")
        meta = previous
    now=datetime.now(timezone.utc)
    def root(text):
        return command(adb,"shell","-T","su",script=header(meta)+f"\nstamp={int(now.timestamp())}\n"+text+"\n")
    before=root(INVENTORY)
    print(before)
    if args.action=="status":
        return
    inventory = before.splitlines()
    if previous:
        if args.action == "install" and f'Runtime {meta["apk"]}' in inventory:
            raise ValueError("Runtime does not match --previous-bundle. This ZIP's runtime is already installed. "
                             "Run install without --previous-bundle to verify or finish staging.")
        check(f'Runtime {previous["apk"]}' in inventory,
              "The installed runtime does not match --previous-bundle")
    elif args.action == "install" and any(f'{slot} {meta["overlay"]}' in inventory for slot in ("active", "next")):
        # The connection may have dropped just after publishing next. Recheck
        # the live files without reinstalling or resetting the start counter.
        print(root(VERIFY_EXISTING))
        return
    args.backup.mkdir(parents=True,exist_ok=True)
    record=args.backup/(now.strftime("%Y%m%dT%H%M%S.%fZ")+"-"+args.action+".txt")
    with record.open("x",encoding="utf8") as f:
        f.write(before+"\n")
        f.write("To revert, use Updates > Lab builds > Turn off. If startup fails, close DD and use park.\n")
    if args.action=="install":
        # Recheck the installed bytes and their extracted library after the
        # inventory. A replacement requires both an empty Lab and an exact
        # previous package. Only this preflight sees the old hashes.
        if previous:
            with record.open("a",encoding="utf8") as f:
                f.write(f'Replacing runtime {previous["apk"]} with {meta["apk"]}\n')
                f.write("Keep both ZIPs. To switch back, park the new build and use the old bundle.\n")
            root(f'payload={previous["apk"]}\ncompositor={previous["compositor"]}\n' + CLEAR + "check_runtime\n")
        else:
            root(CLEAR)
        if previous or "Runtime absent" in inventory:
            flags = ["-r"] if previous else []
            reply=command(adb,"install",*flags,"--no-streaming",str(args.bundle/FILENAME))
            check("Success" in reply,"Runtime install failed: "+reply)
        print("Adding the Lab and compiling DroidDeck. This can take a few minutes.",flush=True)
        print(root(STAGE))
    else:
        print(root(FINISH_PARK if args.action == "finish-park" else PARK))
    print(root(INVENTORY))


if __name__ == "__main__":
    try:
        main()
    except (ValueError, KeyError, TypeError, OSError, subprocess.SubprocessError, zipfile.BadZipFile) as exc:
        sys.exit(str(exc))
