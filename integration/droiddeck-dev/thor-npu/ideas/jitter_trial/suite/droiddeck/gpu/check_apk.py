"""Check the probe and DD hook ABI without installing or executing any APK code."""
from argparse import ArgumentParser
from pathlib import Path
import re
import subprocess
import tempfile
import zipfile

HOOKS = ["libmain_hook.so", "libhook_impl.so"]
RUNTIME = "libc++_shared.so"
PROBE = "libzerogpucheck.so"
SYSTEM = {"libdl.so", "libm.so", "liblog.so", "libandroid.so", "libc.so"}


def require(expr, problem):
    if not expr:
        raise ValueError(problem)


def verify(args, tmp):
    def llvm(tool, *arguments):
        return subprocess.check_output([args.llvm / tool, *arguments], text=True, timeout=30)

    def symbols(path, definition):
        output = llvm("llvm-nm", "-D", "--defined-only" if definition else "--undefined-only", path)
        return {line.split()[-1].split("@")[0] for line in output.splitlines() if line.strip()}

    def verify_elf(path):
        report = llvm("llvm-readelf", "-W", "-l", "-h", "-d", path)
        require("AArch64" in report and "ELF64" in report and "DYN" in report, "expected arm64 ELF")
        alignments = re.findall(r"^\s*LOAD\s+.*?\s(0x[0-9a-fA-F]+)\s*$", report, flags=re.M)
        require(len(alignments) >= 2 and all(int(x, 16) >= 16384 for x in alignments),
                f"{path.name} has a segment below 16 KiB alignment")
        if path.name == PROBE:
            require("/system/bin/linker64" in report and "GNU_RELRO" in report, "expected hardened Android PIE")
        return set(re.findall(r"\(NEEDED\).*?\[([^\]]+)\]", report))

    with zipfile.ZipFile(args.apk) as apk:
        members = apk.namelist()
        for name in HOOKS + [RUNTIME] + ([] if args.probe else [PROBE]):
            path = "lib/arm64-v8a/" + name
            require(members.count(path) == 1, f"expected a single {path}")
            info = apk.getinfo(path)
            require(0 < info.file_size < 8 * 1024 * 1024, "unexpected native library size")
            (tmp / name).write_bytes(apk.read(info))
    probe = args.probe or tmp / PROBE
    require(probe.name == PROBE and verify_elf(probe) <= SYSTEM, "unexpected probe dependency")
    require(not symbols(probe, False) & {"socket", "connect", "execve", "system", "popen"},
            "unexpected service dependency")
    require(verify_elf(tmp / RUNTIME) <= SYSTEM, "unexpected libc++ dependency")
    dyn = symbols(tmp / RUNTIME, True)
    for lib in HOOKS:
        apk_lib = tmp / lib
        expected = symbols(args.reference / lib, True)
        require(symbols(apk_lib, True) == expected, f"{lib} exported API drift")
        need = verify_elf(apk_lib)
        require(need == verify_elf(args.reference / lib), f"{lib} dependency drift")
        require(need <= SYSTEM | {RUNTIME, "libhook_impl.so"}, "unresolved hook dependency")
        cpp = {name for name in symbols(apk_lib, False) if name.startswith(("_Z", "__gxx_", "__cxa_throw"))}
        require(cpp <= dyn, f"{lib} C++ runtime is missing imports")
        print(lib, len(expected), "exports match,", len(cpp), "C++ imports resolved")
    impl = symbols(tmp / "libhook_impl.so", True)
    main = symbols(tmp / "libmain_hook.so", False)
    require("init_hook_param" in impl and {s for s in main if s.startswith("hook_")} <= impl,
            "incompatible hook API")
    for dd in args.dd:
        adreno = dd / "app/src/main/cpp/adrenotools"
        llvm("clang++", "--target=aarch64-linux-android28", "-std=c++20", "-fsyntax-only",
             "-I", adreno, "-I", adreno / "include", Path(__file__).parent / "host/hook_layout.cpp")
    print("PASS: Android arm64, 16 KiB, hook API, NDK string layout and linkage")


if __name__ == "__main__":
    p = ArgumentParser(description=__doc__)
    p.add_argument("--apk", type=Path, required=True)
    p.add_argument("--probe", type=Path, help="External candidate, omit to test the packaged probe")
    p.add_argument("--reference", type=Path, required=True, help="DD build/adrenotools/src/hook")
    p.add_argument("--llvm", type=Path, required=True, help="Android NDK LLVM bin directory")
    p.add_argument("--dd", type=Path, action="append", required=True)
    args = p.parse_args()
    with tempfile.TemporaryDirectory(prefix="zero-gpu-abi-") as folder:
        verify(args, Path(folder))
