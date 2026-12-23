"""Build and verify the Android game layer and ZeroSR worker without a device."""
import hashlib
import json
from pathlib import Path
import re
import subprocess
import tempfile

TRIAL = Path(__file__).resolve().parents[2]
LAYER = Path("layer/out/jitter-trial-android-bionic-aarch64")
LIB = "libVkLayer_thor_jitter_trial.so"
MANIFEST = "VkLayer_thor_jitter_trial.json"
WORKER = Path("npu_sr/zsr_npud")
RECEIPT = "zero-components.json"
EXPORTS = {"vkGetInstanceProcAddr", "vkGetDeviceProcAddr", "vkNegotiateLoaderLayerInterfaceVersion"}


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def inputs(source):
    files = [source / "layer/jitter_trial_layer.c", source / "npu_sr/zsr_npud.cpp",
             source / "compositor/zsr_unfold.h", source / "app/phone/components.py",
             *(source / "layer").glob("*.h"), *(source / "npu_sr").glob("*.h")]
    return {p.relative_to(source).as_posix(): sha(p) for p in files}


def receipt(source, build, ndk):
    return dict(schema=1, ndk=ndk, inputs=inputs(source), outputs={
        str(path): sha(build / path) for path in (LAYER / LIB, LAYER / MANIFEST, WORKER)})


def verify(build, ndk_version, source=TRIAL):
    expected = json.loads((build / RECEIPT).read_text())
    if expected != receipt(source, build, ndk_version):
        raise ValueError("Stale game layer or SR worker. Rebuild phone/components.py.")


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
        # Same explicit Bionic layer as build.ps1. Neither glibc nor implicit injection is needed.
        subprocess.run([binary/"aarch64-linux-android26-clang", "-std=c11", "-O2", "-fPIC",
                        "-fno-stack-protector", "-fvisibility=hidden", "-Wall", "-Wextra", "-Werror",
                        "-Wno-unused-parameter", "-Wno-missing-field-initializers", "-shared", "-fuse-ld=lld",
                        "-Wl,-soname," + LIB, "-Wl,--version-script=" + str(version_map),
                        "-Wl,--no-undefined,--as-needed,-z,relro,-z,now,-z,noexecstack,-Bsymbolic,--build-id=sha1",
                        TRIAL/"layer/jitter_trial_layer.c", "-lc", "-o", layer/LIB], check=True)
        subprocess.run([binary/"llvm-strip", "--strip-unneeded", layer/LIB], check=True)
        dynamic = subprocess.check_output([binary/"llvm-readelf", "-d", layer/LIB], text=True)
        defined = subprocess.check_output([binary/"llvm-nm", "-D", "--defined-only", layer/LIB], text=True)
        if (re.findall(r"NEEDED\)\s+Shared library: \[([^]]+)\]", dynamic) != ["libc.so"] or
                {s.split()[-1] for s in defined.splitlines() if s.split()} != EXPORTS):
            raise ValueError("Unexpected Vulkan layer dependencies or exports")
        manifest = dict(file_format_version="1.2.0", layer=dict(
            name="VK_LAYER_THOR_jitter_trial", type="GLOBAL", library_path="./" + LIB,
            api_version="1.4.335", implementation_version="1",
            description="Sub-pixel jitter injection trial (viewport, SPIR-V BDA, 1x sample_locations)"))
        (layer/MANIFEST).write_text(json.dumps(manifest, indent=2) + "\n")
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
    print("Verified Android Vulkan layer and SR worker", out / RECEIPT)


if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--ndk", type=Path, required=True)
    parser.add_argument("--qairt", type=Path, required=True)
    args = parser.parse_args()
    build(args.output, args.ndk.resolve(), args.qairt.resolve())
