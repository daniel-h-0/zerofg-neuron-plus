"""Verify the dual-path GPU ZeroFG export, driver selection and final APK modules offline."""

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import zipfile

from check_gpu_shaders import binary, recipes, validate
from export_zerofg import CAMERA_SHA256, CONTINUED_SHA256, DISPATCH_SHA256, verify_dispatch

SELECTOR = r"""
#include "df/dispatch/select.h"
#include <cassert>
#include <cstdio>

using namespace zerofg;
static VkPhysicalDeviceProperties hardware{};
static VkDriverId icd = VK_DRIVER_ID_QUALCOMM_PROPRIETARY;
static bool present = true;
static int queries = 0;

static VKAPI_ATTR void VKAPI_CALL query(VkPhysicalDevice, VkPhysicalDeviceProperties2* properties) {
  ++queries;
  auto* driver = static_cast<VkPhysicalDeviceDriverProperties*>(properties->pNext);
  assert(driver->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES);
  properties->properties = hardware;
  driver->driverID = icd;
}
static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL resolve(VkInstance, const char* name) {
  assert(!std::strcmp(name, "vkGetPhysicalDeviceProperties2"));
  return present ? reinterpret_cast<PFN_vkVoidFunction>(query) : nullptr;
}
int main() {
  CreateInfo request{};
  request.vulkan.instance = reinterpret_cast<VkInstance>(&queries);
  request.vulkan.physical_device = reinterpret_cast<VkPhysicalDevice>(&queries);
  request.vulkan.get_instance_proc_addr = resolve;
  request.mode = Mode::kReallyZero;
  for (int i=0; i<2; ++i) {
    icd = i ? VK_DRIVER_ID_MESA_TURNIP : VK_DRIVER_ID_QUALCOMM_PROPRIETARY;
    const uint32_t version = i ? 109457507u : 2150252597u;
    hardware.driverVersion = version;
    std::strcpy(hardware.deviceName, i ? "Turnip Adreno (TM) 740" : "Adreno (TM) 740");
    assert(UseJoinedDispatch(request));
    int before = queries;
    request.backend = Backend::kCompat;
    assert(!UseJoinedDispatch(request));
    request.backend = Backend::kModern;
    assert(!UseJoinedDispatch(request));
    request.backend = Backend::kQcom;
    assert(!UseJoinedDispatch(request));
    request.backend = Backend::kAuto;
    request.mode = Mode::kZero;
    assert(!UseJoinedDispatch(request));
    assert(queries == before);
    request.mode = Mode::kReallyZero;
    present = false;
    assert(!UseJoinedDispatch(request));
    present = true;
    hardware.driverVersion = version - 1;
    assert(!UseJoinedDispatch(request));
    hardware.driverVersion = version + 1;
    assert(!UseJoinedDispatch(request));
    hardware.driverVersion = i ? 2150252597u : 109457507u;
    assert(!UseJoinedDispatch(request));
    hardware.driverVersion = version;
    for (auto name : {"Adreno (TM) 730", "FD7400", "1740", ""}) {
      std::strcpy(hardware.deviceName, name);
      assert(!UseJoinedDispatch(request));
    }
    std::strcpy(hardware.deviceName, "FD740");
    assert(UseJoinedDispatch(request));
    icd = VK_DRIVER_ID_MESA_LLVMPIPE;
    assert(!UseJoinedDispatch(request));
  }
}
"""


def check(root, linked=(), apks=(), *, camera_turn=False, continued_turns=False):
    if camera_turn and continued_turns:
        raise ValueError("Select one camera trial")
    camera = CONTINUED_SHA256 if continued_turns else CAMERA_SHA256
    receipt = {"gpuDispatch": camera if camera_turn or continued_turns else DISPATCH_SHA256}
    verify_dispatch(root, receipt, linked)
    candidate = root / "src/df/dispatch"
    with tempfile.TemporaryDirectory() as scratch:
        tmp = Path(scratch)
        harness = tmp / "select.cc"
        harness.write_text(SELECTOR)
        subprocess.run([os.getenv("CXX", "c++"), "-std=c++20", "-I", root / "include", "-I", root / "src",
                        harness, "-o", tmp / "select"], check=True)
        subprocess.run([tmp / "select"], check=True)
        print("Driver selection and fallback checks passed")
        shutil.copyfile(candidate / "df_common.glsl", tmp / "df_common.glsl")
        forms = [r for r in recipes() if r[1] == "df_final"]
        for ext in ("", "_rgba8"):
            forms.append(("df_clean_t" + ext, "df_clean_t", ["ZFG_DF_IMAGE_OUT"] + (["ZFG_DF_RGBA8"] if ext else [])))
        forms.append(('df_cam', 'df_cam', ['ZFG_DF_CLIST_COUNT']))
        for name, stem, defines in forms:
            source = tmp / (stem + ".comp")
            output = tmp / (name + ".h")
            shutil.copyfile(candidate / source.name, source)
            subprocess.run([sys.executable, root / "tools/compile_vulkan13_shader.py", source, output,
                            f"zerofg_{name}_spv", *("-D" + flag for flag in defines)], check=True)
            if output.read_bytes() != (candidate / output.name).read_bytes():
                raise ValueError("Dispatch rebuild mismatch for " + name)
            for path in (output, root / "shaders/prebuilt/rc3" / output.name):
                module = tmp / "module.spv"
                module.write_bytes(binary(path.read_bytes()))
                validate(module)
        print("Rebuilt 7 selected modules and validated both groups")
        if camera_turn or continued_turns:
            extra = [("df_arc_gate", "df_arc_gate", [])]
            for suffix, stage, flags in (("fit", 0, []), ("check", 1, []), ("store", 2, ["ZFG_DF_IMAGE_OUT"]),
                                         ("rgba", 2, ["ZFG_DF_IMAGE_OUT", "ZFG_DF_RGBA8"])):
                extra.append(("df_arc_" + suffix, "df_arc", [f"ARC_STAGE={stage}", *flags, "ARC_SHARP", "ARC_PATCH"]))
            if continued_turns:
                for source, target in (("df_final_rgba8", "df_fold_rgba"), ("df_final_phase_rgba8", "df_fold_phase")):
                    defines, = (opts for key, _, opts in forms if key == source)
                    extra.append((target, "df_fold", defines))
            for name, stem, defines in extra:
                output = tmp / (name + ".h")
                subprocess.run([sys.executable, root / "tools/compile_vulkan13_shader.py",
                                root / f"shaders/df/{stem}.comp", output, f"zerofg_{name}_spv",
                                *("-D" + key for key in defines)], check=True)
                if output.read_bytes() != (root / "shaders/prebuilt/rc3" / output.name).read_bytes():
                    raise ValueError("Camera rebuild mismatch for " + name)
                module = tmp / "module.spv"
                module.write_bytes(binary(output.read_bytes()))
                validate(module)
            print(f"Rebuilt and validated {len(extra)} additional camera modules")
        for apk in apks:
            with zipfile.ZipFile(apk) as source:
                for name in ("libdroiddeckwayland.so", "libzerogpucheck.so"):
                    key = "lib/arm64-v8a/" + name
                    if source.namelist().count(key) != 1 or source.getinfo(key).file_size > 64 * 1024 * 1024:
                        raise ValueError(f"Unexpected APK member {key}")
                    output = tmp / name
                    output.write_bytes(source.read(key))
                    verify_dispatch(root, receipt, [output])
            print(f"{apk.name} includes both paths in the compositor and probe")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("export", type=Path)
    parser.add_argument("--linked", action="append", default=[], type=Path)
    parser.add_argument("--apk", action="append", default=[], type=Path)
    choice = parser.add_mutually_exclusive_group()
    choice.add_argument("--gpu-continued-turns", action="store_true",
                        help="require camera continuation, border shaders and both dispatch paths")
    choice.add_argument("--gpu-camera-turn", action="store_true",
                        help="require experimental camera fitting and both dispatch paths")
    args = parser.parse_args()
    check(args.export.resolve(), args.linked, args.apk, camera_turn=args.gpu_camera_turn,
          continued_turns=args.gpu_continued_turns)
