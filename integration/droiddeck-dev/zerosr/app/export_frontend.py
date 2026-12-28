"""Export private Zero Android sources without shipping upstream trees, APKs or signing keys."""
import argparse
import difflib
import inspect
import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import zipfile

HERE = Path(__file__).resolve().parent
KOTLIN = {
    "ui": ("ChecksPage", "Controls", "Panel", "ProfilesPage", "TuningPages"),
    "android": ("Checks", "Controller", "Device", "Readings", "Recorder", "Storage"),
    "core": ("Focus", "LabStarts", "Launch", "LaunchScript", "Live", "Meter",
             "Presets", "Probe", "Profiles", "Settings", "Summary", "WineGuard"),
    "phone": ("Activity", "Platform"),
    "lab": ("Platform", "Runtime"),
    "test": ("ControlsTest", "CoreTest"),
}


def export_frontend(output: Path, *, apk: Path, dd_source: Path, base_apk: Path | None = None) -> dict:
    """Run the workspace build modules in isolation from the caller's import paths."""
    subprocess.run([sys.executable, "-B", Path(__file__).resolve(), "--output", output,
                    "--apk", apk, "--dd-source", dd_source,
                    *(["--base-apk", base_apk] if base_apk is not None else [])], check=True)
    return json.loads((output/"frontend.json").read_text(encoding="utf8"))


def hooks():
    import native
    import prepare
    from lab import build_lab as lab

    header = '''"""Shared Android source preparation functions from the private integration."""
import hashlib
import json
from pathlib import Path
import re
import subprocess
import zipfile

from lab.install import BASES, COMMIT

HERE = Path(__file__).resolve().parent
'''
    constants = dict(ROOT=native.ROOT, LAB_ROOT=native.LAB_ROOT, SO=prepare.SO,
                     WAYLAND=prepare.WAYLAND, JAVA=prepare.JAVA, PHONE_LABEL=prepare.PHONE_LABEL,
                     PHONE_BADGE=prepare.PHONE_BADGE, PHONE_VERSION=prepare.PHONE_VERSION)
    functions = (native.once, prepare.digest, prepare.runtime, prepare.verify, prepare.packs,
                 prepare.install_controls, lab.require, lab.read, lab.signer, lab.runtime_identity)
    return (header + "".join(f"{k} = {v!r}\n" for k,v in constants.items()) +
            "".join("\n\n"+inspect.getsource(f) for f in functions))


def check_report(apk, report):
    """Detect pairing a new controller or payload with an old APK during export."""
    with zipfile.ZipFile(apk) as contents:
        if not any(report.encode("ascii") in contents.read(name) for name in contents.namelist()
                   if re.fullmatch(r"classes[0-9]*\.dex", name)):
            raise ValueError("Standalone APK does not contain the source/runtime report ID "+report)


def patches(data, revision):
    import prepare
    from lab import build_lab as lab
    from native import once

    sections = {}

    def edit(name, fn):
        original = data.extractfile(name).read().decode("utf8")
        changed = fn(original)
        if original != changed:
            sections[name] = "".join(difflib.unified_diff(original.splitlines(True), changed.splitlines(True),
                                                          "a/"+name, "b/"+name, n=2))

    def emit():
        text = "".join(sections.values())
        sections.clear()
        if not text:
            raise ValueError("No DroidDeck changes generated")
        return text.replace("\n \n", "\n\n")

    prepare.patch_controls(edit)
    lab.focus_guard(edit, revision)
    yield "android.patch", emit()

    def standalone(name, fn):
        if name != "app/build.gradle":
            return edit(name, fn)

        def unsigned(text):
            result = once(fn(text), "new groovy.json.JsonSlurper().parseText('{}')",
                          "new groovy.json.JsonSlurper().parse(rootProject.file('../addon-packs.json'))")
            # Skip the upstream development keystore. The signed shortcuts APK
            # already lives in the validated runtime, so stageShortcuts is skipped too.
            return result + "\nandroid.buildTypes.release.signingConfig = null\n"

        edit(name, unsigned)

    prepare.patch_phone(standalone, {})
    yield "phone/host.patch", emit()
    lab.patch_lab(edit)
    yield "lab/host.patch", emit()


def stage(output, apk, dd_source, base_apk=None):
    import prepare
    from lab import build_lab as lab
    from frontend import rebuild

    def write(name, text):
        path = output/name
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open("xb") as f:
            f.write(text.replace("\r\n", "\n").encode("utf8"))

    def copy(src, name):
        if not src.is_file() or src.is_symlink() or HERE not in src.resolve().parents:
            raise ValueError("Not an integration source file: "+name)
        write(name, src.read_text(encoding="utf8"))

    if output.exists() or output.is_symlink():
        raise ValueError("Frontend output directory must be new")
    sources = {}
    for group, stems in KOTLIN.items():
        origin = HERE if group == "ui" else HERE/group
        expected = {"Zero"+stem+".kt" for stem in stems}
        if {f.name for f in origin.glob("Zero*.kt")} != expected:
            raise ValueError("Review the Kotlin source list for "+group)
        sources.update({group+"/"+name: origin/name for name in sorted(expected)})
    revision = prepare.CURRENT if base_apk is None else prepare.build_revision(base_apk)
    base, = (k for k,v in prepare.BASES.items() if v == revision)
    apk_digest = prepare.digest(apk)
    files = rebuild.runtime_files(apk)
    if not {prepare.WAYLAND, prepare.SO+"libzerogpucheck.so", prepare.SO+"libzerocheck.so",
            "assets/zero/v81/workers/1080/libresident_skel.so"}.issubset(files):
        raise ValueError("Incomplete Zero runtime")
    with tempfile.TemporaryDirectory() as temp:
        dd = Path(temp)
        (dd/prepare.JAVA/"ui").mkdir(parents=True)
        prepare.install_controls(dd, rebuild.workers(files), revision=revision, programs=files)
        tag = (dd/prepare.JAVA/"session/zero/ZeroAssets.kt").read_text(encoding="utf8")
        build, = re.findall(r'const val build = "([^"]+)"', tag)
    check_report(apk, build)
    with rebuild.source(dd_source, revision) as data:
        source_hash = rebuild.tree(data)
        edits = dict(patches(data, revision))
    output.mkdir(parents=True)
    for name, body in edits.items():
        write(name, body)
    for name, file in sources.items():
        copy(file, name)
    for name in ("phone/test_phone.sh", "lab/install.py", "lab/bundle.py", "lab/AndroidManifest.xml",
                 "lab/README.md"):
        copy(HERE/name, name)
    for src, name in (("rebuild.py", "frontend.py"), ("rebuild.sh", "rebuild.sh"), ("frontend.md", "frontend.md")):
        copy(HERE/"frontend"/src, name)
    write("controls.py", hooks())
    pins = dict(schema=1, revision=revision, base=base, source=source_hash, apk=apk_digest,
                certificate=lab.CERT, reportId=build, runtimeFiles=len(files))
    write("frontend.json", json.dumps(pins, indent=2, sort_keys=True)+"\n")
    return pins


def check_frontend(exported, current):
    """Reject mixed app and Lab sources. Guide and test edits do not change either runtime."""
    inputs = ["frontend.json", "android.patch", "controls.py", "phone/host.patch",
              "lab/host.patch", "lab/AndroidManifest.xml"]
    inputs.extend(f"{group}/Zero{name}.kt" for group, names in KOTLIN.items()
                  if group != "test" for name in names)
    for name in inputs:
        file = exported/name
        if not file.is_file() or file.read_bytes() != (current/name).read_bytes():
            raise ValueError("Candidate frontend mismatch in " + name + ". Rebuild the signed app first.")


def main():
    p = argparse.ArgumentParser(description=__doc__)
    dest = p.add_mutually_exclusive_group(required=True)
    dest.add_argument("--output", type=Path)
    dest.add_argument("--verify", type=Path, help="Check an existing candidate export before building Lab")
    p.add_argument("--apk", type=Path, required=True)
    p.add_argument("--dd-source", type=Path, required=True)
    p.add_argument("--base-apk", type=Path, help="Select the supported base by its publisher APK digest")
    args = p.parse_args()
    if args.verify is not None:
        with tempfile.TemporaryDirectory() as tmp:
            current = Path(tmp)/"frontend"
            pins = stage(current, args.apk, args.dd_source, args.base_apk)
            check_frontend(args.verify, current)
    else:
        pins = stage(args.output, args.apk, args.dd_source, args.base_apk)
    print(json.dumps(pins, sort_keys=True))


if __name__ == "__main__":
    main()
