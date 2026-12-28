"""Build and verify the Android game layer and ZeroSR worker without a device."""
import hashlib
import json
from pathlib import Path
import re
import subprocess
import tempfile

TRIAL = Path(__file__).resolve().parents[2]
LAYER = Path("layer/out/jitter-trial-android-bionic-aarch64")
GLIBC = Path("layer/out/jitter-trial-linux-aarch64")
LIB = "libVkLayer_thor_jitter_trial.so"
MANIFEST = "VkLayer_thor_jitter_trial.json"
WORKER = Path("npu_sr/zsr_npud")
RECEIPT = "zero-components.json"
EXPORTS = {"vkGetInstanceProcAddr", "vkGetDeviceProcAddr", "vkNegotiateLoaderLayerInterfaceVersion"}
IMPORTS = {
    "malloc", "calloc", "realloc", "free", "getenv", "memcpy", "memset", "strlen", "strcmp",
    "strncmp", "vsnprintf", "open", "read", "write", "pwrite", "pread", "flock", "nanosleep",
    "close", "clock_gettime", "getpid", "rename", "unlink",
}


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def inputs(source):
    files = [source / "layer/jitter_trial_layer.c", source / "layer/stub_libc.c", source / "npu_sr/zsr_npud.cpp",
             source / "compositor/zsr_unfold.h", source / "app/phone/components.py",
             *(source / "layer").glob("*.h"), *(source / "npu_sr").glob("*.h")]
    return {p.relative_to(source).as_posix(): sha(p) for p in files}


def receipt(source, build, ndk):
    return dict(schema=2, ndk=ndk, inputs=inputs(source), outputs={
        str(path): sha(build / path) for path in
        (LAYER / LIB, LAYER / MANIFEST, GLIBC / LIB, GLIBC / MANIFEST, WORKER)})


def verify(build, ndk_version, source=TRIAL):
    expected = json.loads((build / RECEIPT).read_text())
    if expected != receipt(source, build, ndk_version):
        raise ValueError("Stale game layer or SR worker. Rebuild phone/components.py.")


def check_layer(binary, library, libc):
    dynamic = subprocess.check_output([binary/"llvm-readelf", "-d", library], text=True)
    defined = subprocess.check_output([binary/"llvm-nm", "-D", "--defined-only", library], text=True)
    if (re.findall(r"NEEDED\)\s+Shared library: \[([^]]+)\]", dynamic) != [libc] or
            {s.split()[-1] for s in defined.splitlines() if s.split()} != EXPORTS):
        raise ValueError(f"Unexpected Vulkan layer dependencies or exports for {libc}")
    if libc == "libc.so.6":
        undefined = subprocess.check_output([binary/"llvm-nm", "-D", "--undefined-only", library], text=True)
        if {s.split()[-1] for s in undefined.splitlines() if s.split()} != {n + "@GLIBC_2.17" for n in IMPORTS}:
            raise ValueError("Unexpected glibc imports in game layer")


def build_glibc(binary, root, version_map):
    # The guest loader cannot load a Bionic library. The link-only libc stub
    # supplies symbol versions without importing a guest sysroot into the NDK.
    # Ship only the layer and its manifest.
    dest = root / GLIBC
    dest.mkdir(parents=True)
    stub_map = root / "stub.map"
    stub_map.write_text("GLIBC_2.17 { global: " + "; ".join(sorted(IMPORTS)) + "; local: *; };\n")
    stub = root / "libc.so.6"
    clang = [binary/"clang", "--target=aarch64-linux-gnu", "-ffreestanding", "-nostdlibinc",
             "-fPIC", "-nostdlib", "-fuse-ld=lld", "-shared"]
    subprocess.run([*clang, "-fno-builtin", "-Wl,-soname,libc.so.6", "-Wl,--version-script=" + str(stub_map),
                    TRIAL/"layer/stub_libc.c", "-o", stub], check=True)
    headers = binary.parent/"sysroot/usr/include"
    subprocess.run([*clang, "-std=c11", "-O2", "-mno-outline-atomics", "-mbranch-protection=standard",
                    "-fno-stack-protector", "-fvisibility=hidden", "-Wall", "-Wextra", "-Werror",
                    "-Wno-unused-parameter", "-Wno-missing-field-initializers",
                    "-idirafter", headers, "-Wl,-soname," + LIB, "-Wl,--version-script=" + str(version_map),
                    "-Wl,--no-undefined,--as-needed,-z,relro,-z,now,-z,noexecstack,-Bsymbolic,--build-id=sha1",
                    "-Wl,--hash-style=both", TRIAL/"layer/jitter_trial_layer.c", stub, "-o", dest/LIB], check=True)
    subprocess.run([binary/"llvm-strip", "--strip-unneeded", dest/LIB], check=True)
    check_layer(binary, dest/LIB, "libc.so.6")
    (dest/MANIFEST).write_bytes((root/LAYER/MANIFEST).read_bytes())


def build(out, ndk, sdk):
    out = out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    if any((out / name).exists() or (out / name).is_symlink() for name in ("layer", "npu_sr", RECEIPT)):
        raise FileExistsError("Choose a build tree with fresh layer and npu_sr directories")
    binary = ndk / "toolchains/llvm/prebuilt/linux-x86_64/bin"
    before = inputs(TRIAL)
    with tempfile.TemporaryDirectory(dir=out) as tmp:
        root = Path(tmp)
        layer = root / LAYER
        layer.mkdir(parents=True)
        (root / WORKER).parent.mkdir()
        version_map = root / "exports.map"
        version_map.write_text("{ global: " + "; ".join(sorted(EXPORTS)) + "; local: *; };\n")
        # Keep Bionic for Android Wine. Select the second layer only in a Linux launch.
        subprocess.run([binary/"aarch64-linux-android26-clang", "-std=c11", "-O2", "-fPIC",
                        "-fno-stack-protector", "-fvisibility=hidden", "-Wall", "-Wextra", "-Werror",
                        "-Wno-unused-parameter", "-Wno-missing-field-initializers", "-shared", "-fuse-ld=lld",
                        "-Wl,-soname," + LIB, "-Wl,--version-script=" + str(version_map),
                        "-Wl,--no-undefined,--as-needed,-z,relro,-z,now,-z,noexecstack,-Bsymbolic,--build-id=sha1",
                        TRIAL/"layer/jitter_trial_layer.c", "-lc", "-o", layer/LIB], check=True)
        subprocess.run([binary/"llvm-strip", "--strip-unneeded", layer/LIB], check=True)
        check_layer(binary, layer/LIB, "libc.so")
        manifest = dict(file_format_version="1.2.0", layer=dict(
            name="VK_LAYER_THOR_jitter_trial", type="GLOBAL", library_path="./" + LIB,
            api_version="1.4.335", implementation_version="1",
            description="Sub-pixel jitter injection trial (viewport, SPIR-V BDA, 1x sample_locations)"))
        (layer/MANIFEST).write_text(json.dumps(manifest, indent=2) + "\n")
        build_glibc(binary, root, version_map)
        subprocess.run([binary/"aarch64-linux-android33-clang++", "-std=c++17", "-O3", "-fPIE", "-pie",
                        "-fexceptions", "-frtti", "-static-libstdc++", "-Wall", "-Wno-unused-function",
                        "-Wno-c99-designator", "-Wno-reorder-init-list", "-Wno-missing-field-initializers",
                        "-I", sdk/"include/QNN", "-I", sdk/"share/QNN/converter/jni",
                        TRIAL/"npu_sr/zsr_npud.cpp", "-ldl", "-o", root/WORKER], check=True)
        subprocess.run([binary/"llvm-strip", "--strip-unneeded", root/WORKER], check=True)
        record = receipt(TRIAL, root, ndk.name)
        if record["inputs"] != before:
            raise ValueError("Sources changed during build")
        for name in ("layer", "npu_sr"):
            (root/name).rename(out/name)
        with (out/RECEIPT).open("x") as f:
            json.dump(record, f, indent=2, sort_keys=True)
            f.write("\n")
    verify(out, ndk.name)
    print("Verified Bionic and glibc Vulkan layers and SR worker", out / RECEIPT)


if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--ndk", type=Path, required=True)
    parser.add_argument("--qairt", type=Path, required=True)
    args = parser.parse_args()
    build(args.output, args.ndk.resolve(), args.qairt.resolve())
