"""Host build of a DD Lab overlay and a separate signed, no-activity runtime."""
from pathlib import Path
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tarfile
import zipfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from native import ROOT, LAB_ROOT, STARTUP, app_config, once
from prepare import BASES, COMMIT, CURRENT, FG_PATCH, FLOW_SHA, JAVA, SO, WAYLAND, digest, install_controls, patch_controls
from prepare import PHONE_BADGE, PHONE_LABEL, verify_overlay, verify_pair, verify_probe

CERT = "0fc8c0e681fdd383a17e763f32940898e48099670876f6f90234068eb84ac8f2"
STOCK = "com.droiddeck.launcher"
APP = "com.droiddeck.zerolab.runtime.v2"


def require(ok, why):
    if not ok:
        raise ValueError(why)


def read(*cmd):
    return subprocess.check_output(cmd, text=True)


def signer(path):
    data = read("apksigner", "verify", "--print-certs", path)
    result, = re.findall(r"certificate SHA-256 digest: ([a-f0-9]{64})", data)
    return result


def ids(apk):
    table = read("aapt2", "dump", "resources", apk)
    result = {}
    selected = False
    for line in table.splitlines():
        fields = line.split()
        if len(fields) >= 2 and fields[0] == "Package":
            selected = fields[1] == "name=" + STOCK
        if selected and len(fields) >= 3 and fields[0] == "resource" and re.fullmatch("0x[0-9a-fA-F]+", fields[1]):
            result[fields[2]] = fields[1]
    require(len(result) > 1000, "invalid DD resource table")
    return result


def focus_guard(edit, revision=COMMIT):
    # Compose can re-enter while disposing the last selected pane. Automatic
    # search must not redirect to that detached button. Keep DD's explicit
    # page focus, back, rail navigation and directional exit handling.
    def screen(s):
        if revision != COMMIT:
            # Later bases fix automatic entry for dual displays upstream.
            require("if (s.dualScreen) FocusRequester.Default else frontFocus.paneEntry()" in s, "focus routing drift")
            return s
        for name in ("paneEntry()", "railFor(railSelection)"):
            s = once(s, "enter = { frontFocus." + name + " }",
                     "enter = { FocusRequester.Default }")
        return s
    edit(JAVA+"ui/FrontEndScreen.kt", screen)


def runtime_identity(base, files):
    # Two publisher builds can have the same versionName. Include every
    # native file and worker, before the overlay embeds the resulting ID.
    revision = BASES[base]
    require(WAYLAND in files and "assets/lab/overlay.apk" not in files, "runtime file set")
    table = {name: hashlib.sha256(value).hexdigest() for name, value in files.items()}
    material = json.dumps([base, table], sort_keys=True, separators=(",", ":")).encode()
    return "2.0-" + revision[:7] + "-" + hashlib.sha256(material).hexdigest()


def patch_lab(edit):
    edit(JAVA+"ui/LabBuilds.kt", lambda s: once(s,
         "            val rows = mutableListOf<@Composable () -> Unit>()",
         """            val rows = mutableListOf<@Composable () -> Unit>()
            if (active != null && canRestart) rows += {
                Box(Modifier.padding(12.dp)) { ZeroLabEntry(compact = true) }
            }"""))
    edit(JAVA+"runtime/NativeGuest.kt", lambda s: once(s, "    fun init(context: Context) {",
         "    fun init(context: Context) {\n        com.droiddeck.launcher.ui.ZeroRuntime.started(context)"))
    for name in ("wayland/WaylandCompositor.java","gpu/LsfgNative.java","hud/HudFrames.kt"):
        edit(JAVA+name, lambda s: once(s, 'System.loadLibrary("droiddeckwayland")',
                                      "com.droiddeck.launcher.ui.ZeroRuntime.load()"))


def update_sources(dd, original, fingerprint, workers, revision, runtime_id):
    require(not (dd / ".git").exists(), "use a dedicated source export")
    with tarfile.open(original) as tar:
        require(tar.pax_headers.get("comment") == revision, "source pin")
        def edit(name, fn):
            require(name.startswith(JAVA) and name.endswith((".kt", ".java")), name)
            text = fn(tar.extractfile(name).read().decode())
            (dd / name).write_text(text, encoding="utf8")
        patch_controls(edit)
        focus_guard(edit, revision)
        patch_lab(edit)
        for name in ("app/build.gradle", "app/src/main/AndroidManifest.xml", JAVA+"App.kt",
                     JAVA+"core/AppLanguage.kt", JAVA+"lab/LabOverlay.kt"):
            require((dd / name).read_bytes() == tar.extractfile(name).read(), "altered base file " + name)
    install_controls(dd, workers, lab=True, fingerprint=fingerprint, runtime_id=runtime_id, revision=revision)


def verify_phone_inputs(release, lab, apk):
    """Both compositors must use the same code, with separate data roots."""
    native = release / "native"
    phone = json.loads((native/"build.json").read_text(encoding="utf-8-sig"))
    require(phone["zeroLab"] and not phone["droidDeckLab"] and not lab["zeroLab"] and lab["droidDeckLab"],
            "wrong Android build kind")
    verify_pair(native, phone)
    verify_probe(release, phone)
    require(phone.get("gpuDispatch") == lab.get("gpuDispatch"), "phone and Lab use different GPU dispatch")
    for key in STARTUP:
        require((key in phone) == (key in lab) and phone.get(key) is lab.get(key),
                "phone and Lab use different SR startup options")
    for key in ("gpuFastDrop", "gpuPacedGroups"):
        require((key in phone) == (key in lab) and phone.get(key) == lab.get(key),
                "phone and Lab use different GPU planners")
    for k in ("droiddeck", "reference", "ndk", "runtime", "zerofg", "directRgba8", "denseFlow", "zeroFgPatch"):
        require(lab[k] == phone[k], "phone and Lab use different " + k)
    def sources(metadata, root):
        files = dict(metadata["overlay"])
        cfg = app_config(root, metadata)
        require(files.pop("zero_app_config.h") == hashlib.sha256(cfg.encode()).hexdigest(),
                "unexpected compositor data directory")
        return files
    require(sources(lab, LAB_ROOT) == sources(phone, ROOT), "different compositor source inputs")
    for entry, expected in ((WAYLAND,phone["compositor"]), (SO+"libzerocheck.so",phone["pairCheck"]),
                            (SO+"libzerogpucheck.so",digest(release/"gpu/libzerogpucheck.so"))):
        require(hashlib.sha256(apk.read(entry)).hexdigest() == expected, "stale APK member " + entry)


def build():
    dd, b, out, sdk, work, key, password = (Path(os.environ[k]).resolve() for k in
        ("DD","B","Z","ANDROID_HOME","ZLAB","KEY_STORE","KEY_PASSWORD_FILE"))
    base, zero = b/"official.apk", Path(os.environ["ZERO_APK"]).resolve()
    base_sha = digest(base)
    revision = BASES.get(base_sha)
    require(revision, "wrong base")
    require(signer(zero) == CERT and digest(zero) == os.environ["ZERO_SHA256"], "wrong standalone build")
    package = read("aapt2", "dump", "badging", zero).splitlines()[0]
    require(package.startswith(PHONE_BADGE), "expected DroidDeck " + PHONE_LABEL)
    require(signer(base) == (dd/"keystore/release-signer.sha256").read_text().strip(), "base signer")
    cert = CERT
    native = out / "native"
    manifest = json.loads((native/"build.json").read_text(encoding="utf-8-sig"))
    wayland = native/"libdroiddeckwayland.so"
    require(manifest["droidDeckLab"] and manifest["droiddeck"] == revision and
            manifest["denseFlow"] == FLOW_SHA and manifest["zeroFgPatch"] == digest(FG_PATCH) and
            manifest["compositor"] == digest(wayland), "wrong compositor")
    files = {}
    verify_overlay(manifest, LAB_ROOT)
    verify_pair(native, manifest)
    with zipfile.ZipFile(zero) as z:
        require(len(z.namelist()) == len(set(z.namelist())), "duplicate standalone APK entry")
        verify_phone_inputs(zero.parent, manifest, z)
        for n in z.namelist():
            if n.startswith(("assets/zero/",SO+"libQnn",SO+"libzero")):
                files[n] = z.read(n)
    # The diagnostic runs from the signed companion's own library directory.
    with zipfile.ZipFile(base) as publisher, zipfile.ZipFile(zero) as standalone:
        require(hashlib.sha256(publisher.read(WAYLAND)).hexdigest() == manifest["reference"],
                "native ABI was checked against a different base")
        for name in ("libc++_shared.so", "libhook_impl.so", "libmain_hook.so"):
            files[SO+name] = publisher.read(SO+name)
            require(standalone.read(SO+name) == files[SO+name], "standalone built for a different base")
    require(SO+"libQnnHtpPrepare.so" in files, "missing QNN graph preparation library")
    require(SO+"libzerogpucheck.so" in files, "missing Vulkan diagnostic")
    files[WAYLAND] = wayland.read_bytes()
    files[SO+"libzerocheck.so"] = (native/"libzerocheck.so").read_bytes()
    for k in (WAYLAND, SO+"libzerocheck.so"):
        require(LAB_ROOT.encode() in files[k] and ROOT.encode() not in files[k], "wrong lab directory")
    workers = {n.removeprefix("assets/zero/"): hashlib.sha256(data).hexdigest()
               for n,data in files.items() if n.startswith("assets/zero/") and n.endswith((".so",".ctx",".json"))}
    require(any(name.startswith("v81/") for name in workers), "phone runtime lacks v81 workers")
    runtime_id = runtime_identity(base_sha, files)
    update_sources(dd,b/"pinned.tar",cert,workers,revision,runtime_id)
    stable = ids(base)
    (work/"ids.txt").write_text("".join(f"{STOCK}:{k} = {v}\n" for k,v in stable.items()))
    vendor = (dd/"tools/agent/dd-lab-build").read_text()
    init = vendor.split('cat > "$resource_init.part.$$" <<\'EOF\'\n')[1].split("\nEOF")[0]
    (work/"link.gradle").write_text(init+"\n")
    env = dict(os.environ,DROIDDECK_SOURCE_COMMIT=revision,DROIDDECK_BUILD_LABEL="lab on main at "+revision[:7],
               DROIDDECK_BUILD_TREE_STATE="clean",GITHUB_HEAD_REF="Zero Lab")
    for k in ("GITHUB_ACTIONS","SGDB_API_KEY","DROIDDECK_PR_NUMBER"):
        env.pop(k,None)
    subprocess.run(["./gradlew","--offline","--no-configuration-cache","--max-workers="+os.environ.get("THOR_JOBS","5"),
        "-PskipRust=true","-x","buildVkBridgeServer","-x","stageSessionScripts","-x","stageRuntimeAssets","--init-script",work/"link.gradle",
        "-PdroiddeckLabStableIds="+str(work/"ids.txt"),":app:processReleaseResources",":app:mergeDexRelease"],
        cwd=dd,env=env,check=True)
    inter = dd/"app/build/intermediates"
    linked, = (inter/"linked_resources_binary_format/release/processReleaseResources").glob("*.ap_")
    overlay = work / "overlay.apk"
    shutil.copyfile(linked,overlay)
    dexes = sorted((inter/"dex/release/mergeDexRelease").glob("classes*.dex"))
    require(dexes and dexes[0].name=="classes.dex","DEX missing")
    with zipfile.ZipFile(overlay,"a",compression=zipfile.ZIP_DEFLATED) as z:
        for dex in dexes:
            z.write(dex,dex.name)
        require(not any(k.startswith("lib/") for k in z.namelist()), "native payload in overlay")
    linked_ids = ids(overlay)
    require(all(linked_ids.get(k) == v for k,v in stable.items()), "resource ID drift")
    print("DD resource IDs matched",len(stable),"DEX files",len(dexes))
    files["assets/lab/overlay.apk"] = overlay.read_bytes()
    minimal, aligned = work/"runtime-unsigned.apk",work/"runtime-aligned.apk"
    manifest_xml = work/"AndroidManifest.xml"
    manifest_xml.write_text(once((HERE/"AndroidManifest.xml").read_text(encoding="utf8"),
                                 "@RUNTIME_ID@", runtime_id), encoding="utf8")
    subprocess.run(["aapt2","link","-I",sdk/"platforms/android-34/android.jar",
                    "--manifest",manifest_xml,"-o",minimal],check=True)
    with zipfile.ZipFile(minimal,"a",compression=zipfile.ZIP_DEFLATED) as z:
        for name,data in files.items():
            z.writestr(name,data)
    subprocess.run(["zipalign","-f","4",minimal,aligned],check=True)
    result = out/"Zero-Lab-Runtime-02.apk"
    subprocess.run(["apksigner","sign","--ks",key,"--ks-pass","file:"+str(password),
                    "--v4-signing-enabled","false","--out",result,aligned],check=True)
    require(signer(result) == cert, "runtime signer mismatch")
    require("versionName='" + runtime_id + "'" in read("aapt2","dump","badging",result).splitlines()[0],
            "wrong runtime identity")
    with zipfile.ZipFile(result) as z:
        require(all(z.read(n)==v for n,v in files.items()),"runtime byte mismatch")
        require(not any(n.endswith(".dex") for n in z.namelist()),"unexpected executable app code")
    config = dict(package=STOCK,base=base_sha,baseCommit=revision,runtime=APP,apk=digest(result),
                  overlay=digest(overlay),compositor=digest(wayland),certificate=cert,label="Zero Lab 02 @ "+revision[:7])
    (out/"lab.json").write_text(json.dumps(config,indent=2)+"\n")
    print(config)


if __name__ == "__main__":
    build()
