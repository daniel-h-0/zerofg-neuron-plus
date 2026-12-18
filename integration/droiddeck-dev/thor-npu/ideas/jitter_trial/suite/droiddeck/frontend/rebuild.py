"""Build the private Android frontends from a pinned source tree. Never sign or deploy."""
import argparse
from contextlib import contextmanager
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import subprocess
import sys
import tarfile
import tempfile
import zipfile

HERE = Path(__file__).resolve().parent


def check(ok, why):
    if not ok:
        raise ValueError(why)


def safe_name(name):
    check(name and "\\" not in name and ":" not in name and
          all(x not in ("", ".", "..", ".git") for x in name.split("/")), "Unsafe archive member")
    return PurePosixPath(name)


@contextmanager
def source(source_path, revision):
    """Read the pinned commit, never the working tree. Also accept a matching git archive."""
    with tempfile.TemporaryDirectory() as work:
        path = source_path.resolve(strict=True)
        if path.is_dir():
            archive = Path(work)/"dd.tar"
            subprocess.run(["git", "-C", path, "-c", "core.autocrlf=false", "archive", "--format=tar",
                            "--output="+str(archive), revision, "--", "app", "gradle", "gradlew", "gradle.properties",
                            "build.gradle", "settings.gradle", "keystore/release-signer.sha256", "tools",
                            "docs/agent-control.md",
                            "shortcuts", "xr-core"], check=True, env=dict(os.environ, GIT_NO_LAZY_FETCH="1"))
            path = archive
        with tarfile.open(path) as data:
            check(data.pax_headers.get("comment") == revision, "Wrong DroidDeck git archive")
            yield data


def tree(data, dest=None):
    """Copy only the Android build inputs. Skip unrelated overlays, symlinks and signing material."""
    fingerprints = {}
    for item in data.getmembers():
        if not item.isfile():
            continue
        name = item.name
        if not (name.startswith(("app/", "gradle/", "tools/", "shortcuts/", "xr-core/")) or
                name in ("gradlew", "gradle.properties", "build.gradle", "settings.gradle",
                         "docs/agent-control.md", "keystore/release-signer.sha256")):
            continue
        if name.startswith(("tools/desktop-kde/overlay/", "tools/ubuntu/overlay-runtime/")):
            continue
        path = safe_name(name)
        check(name not in fingerprints and path.suffix.lower() not in (".p12", ".key", ".jks", ".keystore", ".pem", ".pfx"),
              "Duplicate or unexpected signing input")
        body = data.extractfile(item).read()
        fingerprints[name] = hashlib.sha256(body).hexdigest()
        if dest is not None:
            target = dest/path
            target.parent.mkdir(parents=True, exist_ok=True)
            with target.open("xb") as f:
                f.write(body)
            if item.mode & 0o111:
                target.chmod(0o755)
    check("gradlew" in fingerprints and "app/build.gradle" in fingerprints, "Incomplete Android source")
    return hashlib.sha256(json.dumps(fingerprints, sort_keys=True, separators=(",", ":")).encode()).hexdigest()


def runtime_files(apk, dest=None):
    with zipfile.ZipFile(apk) as z:
        check(len(set(z.namelist())) == len(z.namelist()), "Duplicate APK member")
        files = {}
        for member in z.infolist():
            name = member.filename
            if (member.is_dir() or not name.startswith(("lib/", "assets/")) or
                    name in ("assets/dexopt/baseline.prof", "assets/dexopt/baseline.profm")):
                continue
            rel = safe_name(name)
            data = z.read(member)
            files[name] = hashlib.sha256(data).hexdigest()
            if dest is not None:
                target = dest/rel
                target.parent.mkdir(parents=True, exist_ok=True)
                with target.open("xb") as f:
                    f.write(data)
    return files


def workers(files):
    return {n.removeprefix("assets/zero/"): h for n,h in files.items()
            if n.startswith("assets/zero/") and n.endswith((".so", ".ctx", ".json"))}


def validate_lab(bundle, stock, pins, hooks):
    from lab import install
    check(hooks.digest(stock) == pins["base"], "This Lab requires the pinned DroidDeck publisher APK")
    meta = install.inputs(bundle)
    carrier = bundle/install.FILENAME
    check(meta["base"] == pins["base"] and meta["certificate"] == pins["certificate"] == hooks.signer(carrier),
          "Unexpected Lab base or signer")
    with zipfile.ZipFile(carrier) as z:
        check(len(z.namelist()) == len(set(z.namelist())), "Duplicate Lab APK member")
        files = {n: z.read(n) for n in z.namelist()
                 if n.startswith(("lib/", "assets/zero/")) and not n.endswith("/")}
    identity = hooks.runtime_identity(meta["base"], files)
    badging = hooks.read("aapt2", "dump", "badging", carrier).splitlines()[0]
    check(badging.startswith(f"package: name='{install.RUNTIME}' versionCode='2' versionName='{identity}'"),
          "Lab runtime identity mismatch")
    return workers({n: hashlib.sha256(b).hexdigest() for n,b in files.items()}), identity


def compile_frontend(args):
    import controls as hooks
    pins = json.loads((HERE/"frontend.json").read_text(encoding="utf8"))
    output = args.out.absolute()
    dd = output/"dd"
    revision = pins["revision"]
    check(not output.exists() and not output.is_symlink(), "OUT must be a new directory")
    if args.lab:
        hashes, identity = validate_lab(args.lab_bundle, args.stock_apk, pins, hooks)
    else:
        check(hooks.digest(args.apk) == pins["apk"], "Wrong standalone APK digest for this export")
        check(hooks.signer(args.apk) == pins["certificate"], "Unexpected standalone signer")
        package = hooks.read("aapt2", "dump", "badging", args.apk).splitlines()[0]
        check(package.startswith("package: name='com.droiddeck.launcher.zero' versionCode='24' "
                                 "versionName='0.8.0085-zero.3'"), "Expected DroidDeck Zero 03")
        config = hooks.read("apkanalyzer", "dex", "code", "--class", "com.droiddeck.launcher.BuildConfig", args.apk)
        packs = hooks.packs(config, revision)
    output.mkdir()
    with source(args.dd_source, revision) as data:
        check(tree(data, dd) == pins["source"], "DroidDeck source files differ from the pinned export")
    host = "lab" if args.lab else "phone"
    for patch in (HERE/"android.patch", HERE/host/"host.patch"):
        subprocess.run(["git", "apply", "--no-index", "--whitespace=error", patch], cwd=dd, check=True,
                       env=dict(os.environ, GIT_CEILING_DIRECTORIES=str(output)))
    # Recreate the original relative names for the report's source/payload fingerprint.
    with tempfile.TemporaryDirectory(dir=output) as scratch:
        hooks.HERE = Path(scratch)
        for group in ("ui", "android", "core", host, "test"):
            for file in (HERE/group).glob("Zero*.kt"):
                target = hooks.HERE/("" if group == "ui" else group)/file.name
                target.parent.mkdir(exist_ok=True)
                target.write_bytes(file.read_bytes().replace(b"\r\n", b"\n"))
        if args.lab:
            hooks.install_controls(dd, hashes, revision=revision, lab=True,
                                   fingerprint=pins["certificate"], runtime_id=identity)
        else:
            files = runtime_files(args.apk, output/"binary")
            (output/"addon-packs.json").write_text(json.dumps(packs, sort_keys=True))
            (output/"expected.json").write_text(json.dumps(files, sort_keys=True))
            hooks.install_controls(dd, workers(files), revision=revision, programs=files)
    print("Prepared", host, revision, dd, flush=True)
    if args.prepare_only:
        return
    env = {k: os.environ[k] for k in ("PATH", "HOME", "JAVA_HOME", "ANDROID_HOME", "GRADLE_USER_HOME",
                                      "LANG", "TMPDIR") if k in os.environ}
    # Prevent Gradle from discovering the branch of an unrelated parent repository.
    env.update(DROIDDECK_SOURCE_COMMIT=revision, DROIDDECK_BUILD_TREE_STATE="clean",
               DROIDDECK_BUILD_LABEL="Zero 03", GIT_CEILING_DIRECTORIES=str(output))
    if args.lab:
        env.update(DROIDDECK_BUILD_LABEL="lab on main at "+revision[:7], GITHUB_HEAD_REF="Zero Lab")
    targets = ([":app:compileReleaseKotlin", ":app:compileReleaseJavaWithJavac"] if args.lab
               else [":app:assembleRelease", "-x", "lintVitalRelease"])
    subprocess.run(["./gradlew", "--offline", "--no-configuration-cache", "--max-workers=4",
                    "-PskipRust=true", "-PsgdbApiKey=", *targets, "-x", "stageShortcuts",
                    "-x", "buildVkBridgeServer", "-x", "verifyRuntimeInputs"], cwd=dd, env=env, check=True)
    if args.lab:
        print("Lab frontend compiled. No runtime or installer was built.")
        return
    result = dd/"app/build/outputs/apk/release/app-release-unsigned.apk"
    hooks.verify(output, result)
    check(hooks.read("aapt2", "dump", "badging", result).splitlines()[0] == package, "Standalone package changed")
    subprocess.run(["zipalign", "-c", "4", result], check=True)
    print("Unsigned standalone frontend:", result)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--dd-source", type=Path, required=True)
    p.add_argument("--out", type=Path, required=True)
    p.add_argument("--lab", action="store_true")
    p.add_argument("--prepare-only", action="store_true")
    p.add_argument("--stock-apk", type=Path)
    p.add_argument("--lab-bundle", type=Path)
    p.add_argument("--apk", type=Path)
    args = p.parse_args()
    if args.lab:
        if not args.stock_apk or not args.lab_bundle or args.apk:
            p.error("--lab requires --stock-apk and --lab-bundle only")
    elif not args.apk or args.stock_apk or args.lab_bundle:
        p.error("Standalone requires --apk only")
    compile_frontend(args)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, KeyError, tarfile.TarError, subprocess.CalledProcessError, zipfile.BadZipFile) as exc:
        sys.exit(str(exc))
