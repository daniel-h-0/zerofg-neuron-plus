"""Prepare a private, no-root DD Zero APK for v73 and SM8850. Use a fresh checkout."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile
import tempfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from native import ROOT, LAB_ROOT
from phone.components import verify as verify_components
from prepare import PHONE_APK, PHONE_BADGE, PHONE_LABEL, BASES, install_controls, prepare, verify, SO, digest
from lab.build_lab import focus_guard, read, signer, CERT
sys.path.insert(0, str(HERE.parents[1] / "suite"))
from verify_sr import validate as verify_context


def check(ok, message):
    if not ok:
        raise ValueError(message)


def ndk_notices(ndk, owner_ndk=None):
    """Keep each distinct notice from the app and the static C++ worker launchers."""
    files = {}
    for name, suffix in (("NOTICE", "NOTICE.txt"), ("NOTICE.toolchain", "TOOLCHAIN-NOTICE.txt")):
        files["assets/zero/NDK-" + suffix] = ndk / name
        if owner_ndk and digest(ndk / name) != digest(owner_ndk / name):
            files["assets/zero/OWNER-NDK-" + suffix] = owner_ndk / name
    return files


def validate_context(data, ratio, target="v81"):
    check(target in ("v73", "v81") and ratio in (15,20), "unexpected model")
    try:
        return verify_context(data, target, f"zerosr{ratio}")
    except (KeyError, TypeError, IndexError) as error:
        raise ValueError("incomplete tensor description") from error


def inspect_contexts(assets, sdk, work):
    """Read the exact four files going into the APK, including the v73 payload."""
    env = dict(os.environ, LD_LIBRARY_PATH=str(sdk/"lib/x86_64-linux-clang") + ":" +
               os.environ.get("QNN_HOST_LIBS", ""))
    with tempfile.TemporaryDirectory(dir=work) as tmp:
        for target, prefix in (("v73", ""), ("v81", "v81/")):
            for ratio in (15, 20):
                f = assets/f"{prefix}workers/sr/ctx/zerosr{ratio}_opt3.ctx"
                report = Path(tmp)/f"inspect-{target}-{ratio}.json"
                subprocess.run([sdk/"bin/x86_64-linux-clang/qnn-context-binary-utility",
                                "--context_binary", f, "--json_file", report],check=True,env=env)
                validate_context(json.loads(report.read_text()),ratio,target)


def verify_diagnostics(binary):
    """Reject a Lab overlay or pre-checkpoint native build even if its own hashes match."""
    required = {
        "libdroiddeckwayland.so": (ROOT.encode(),),
        "libzerocheck.so": (ROOT.encode(), b"ZERO_SR_REPORT=1"),
        "libzerosr.so": (b"ZERO_SR_REPORT", b"zero_sr_stage=%s"),
    }
    for name, markers in required.items():
        data = (binary/SO/name).read_bytes()
        check(LAB_ROOT.encode() not in data and all(tag in data for tag in markers),
              "wrong phone runtime or missing startup diagnostics in " + name)


def main():
    v, kit, sdk, out, old, payload, dest = [Path(os.environ[k]).resolve() for k in
        ("V","KIT","SDK","OUT","OLD","PAYLOAD","B")]
    dd = v/"dd"
    revision = BASES[digest(old/"official.apk")]
    check(signer(old/"official.apk") == (dd/"keystore/release-signer.sha256").read_text().strip(),
          "publisher signature")
    metadata = json.loads((dest/"native/build.json").read_text(encoding="utf-8-sig"))
    verify_components(dest, metadata["ndk"])
    prepare(v,old,kit,payload,sdk,Path(shutil.which("apkanalyzer")),release=dest)
    expected = json.loads((v/"expected.json").read_text())
    objcopy = Path(os.environ["HEX"])/"tools/HEXAGON_Tools/19.0.04/Tools/bin/hexagon-llvm-objcopy"
    adreno = dd/"app/src/main/cpp/adrenotools"
    ndk_version = metadata["ndk"]
    ndk = (Path(os.environ["ANDROID_NDK_HOME"]) if os.environ.get("ANDROID_NDK_HOME")
           else Path(os.environ["ANDROID_HOME"])/"ndk"/ndk_version)
    owner_ndk = os.environ.get("ZERO_OWNER_NDK")
    extra = {
        "assets/zero/CHANGES.txt":HERE/"CHANGES.txt",
        "assets/zero/LICENSE-ZeroFG.txt":dest/"native/zfg/LICENSE",
        "assets/zero/LICENSE-adrenotools.txt":adreno/"LICENSE",
        "assets/zero/LICENSE-linkernsbypass.txt":adreno/"lib/linkernsbypass/LICENSE",
        **ndk_notices(ndk, Path(owner_ndk) if owner_ndk else None),
        SO+"libQnnHtpV81Stub.so":sdk/"lib/aarch64-android/libQnnHtpV81Stub.so",
        "assets/zero/v81/workers/sr/libQnnHtpV81Skel.so":sdk/"lib/hexagon-v81/unsigned/libQnnHtpV81Skel.so",
        "assets/zero/TRAINING-NOTICE.txt":kit/"npu_sr/zerosr15/NOTICE.txt",
    }
    check(digest(sdk/"lib/hexagon-v73/unsigned/libQnnHtpV73Skel.so") ==
          expected["assets/zero/workers/sr/libQnnHtpV73Skel.so"], "QAIRT v73 skeleton mismatch")
    for name in ("libQnnHtp.so","libQnnSystem.so","libQnnHtpPrepare.so","libQnnHtpV73Stub.so"):
        check(digest(sdk/"lib/aarch64-android"/name) == expected[SO+name], "QAIRT mismatch")
    # Keep the host C++ runtime local to Qualcomm tools. Android zipalign
    # loads an incompatible linker script if that directory leaks into its path.
    env = os.environ.copy()
    if env.get("QNN_HOST_LIBS"):
        env["LD_LIBRARY_PATH"] = env["QNN_HOST_LIBS"]
    for h in ("720","1080"):
        check((out/h/"resident_stub.c").read_bytes() == (kit/"neuron_fg"/h/"resident_stub.c").read_bytes(),
              "FastRPC interface changed")
        f = out/h/"libresident_skel.so"
        check(f.read_bytes()[36:40] == b"\x81\0\0\0", "expected Hexagon v81 ELF")
        # Do not distribute local compiler command lines or host source paths.
        # The client, v73 skeleton and both owners come from a single kit.
        # Keep prepare()'s owner and run the same path audit as for v81.
        extra[SO+f"libzero{h}.so"] = kit/"neuron_fg"/f"owner{h}"
        for arch, original_skel in (("v81/",f), ("",kit/"neuron_fg"/h/f.name)):
            clean = out/h/("phone81.so" if arch else "phone73.so")
            subprocess.run([objcopy,"--remove-section=.comment",original_skel,clean],check=True,env=env)
            extra[f"assets/zero/{arch}workers/{h}/{f.name}"] = clean
    for ratio in (15,20):
        f = out/f"zerosr{ratio}_opt3.ctx"
        extra["assets/zero/v81/workers/sr/ctx/"+f.name] = f
    for name, path in extra.items():
        if path.name.endswith(".so") or path.name.startswith("owner"):
            data = path.read_bytes().replace(b"\\", b"/")
            check(not any(x in data for x in (b"/Users/", b"/home/")), "host path in " + name)
        binary = v/"binary"/name
        binary.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(path,binary)
        expected[name] = digest(path)
    verify_diagnostics(v/"binary")
    inspect_contexts(v/"binary/assets/zero", sdk, out)
    (v/"expected.json").write_text(json.dumps(expected,indent=2))
    with tarfile.open(old/"pinned.tar") as tar:
        def edit(name, fn):
            (dd/name).write_text(fn(tar.extractfile(name).read().decode()))
        focus_guard(edit, revision)
    workers = {n.removeprefix("assets/zero/"): h for n,h in expected.items()
               if n.startswith("assets/zero/") and n.endswith((".so",".ctx",".json"))}
    install_controls(dd, workers, revision=revision, programs=expected)
    subprocess.run(["./gradlew","--offline","--no-configuration-cache","--max-workers="+os.environ.get("THOR_JOBS","5"),"-PskipRust=true",
                    "-PsgdbApiKey=",":app:assembleRelease","-x","stageShortcuts","-x","lintVitalRelease",
                    "-x","buildVkBridgeServer","-x","verifyRuntimeInputs",
                    "-x","stageSessionScripts","-x","stageRuntimeAssets"],
                   cwd=dd, env=dict(os.environ, DROIDDECK_BUILD_LABEL=PHONE_LABEL, DROIDDECK_SOURCE_COMMIT=revision, SGDB_API_KEY=""), check=True)
    result = dest/PHONE_APK
    check(not result.exists() and not result.is_symlink(), "choose a fresh APK output")
    subprocess.run(["apksigner","sign","--ks",os.environ["KEY_STORE"],
                    "--ks-pass","file:"+os.environ["KEY_PASSWORD_FILE"],"--v4-signing-enabled","false",
                    "--out",result,dd/"app/build/outputs/apk/release/app-release.apk"],check=True)
    check(signer(result) == CERT, "unexpected APK signer")
    check(read("aapt2", "dump", "badging", result).splitlines()[0].startswith(PHONE_BADGE),
          "unexpected signed package or version")
    subprocess.run(["zipalign","-c","4",result],check=True)
    verify(v,result)


if __name__ == "__main__":
    main()
