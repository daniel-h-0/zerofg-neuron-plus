#!/usr/bin/env bash
# Host-only. Make the build directory that check.sh and the renderer use: the Vulkan
# headers of the Android NDK, the renderer's shaders, one vertex shader for patch_test and the
# layer's manifest. layer/jitter_dci_sizes.h is generated for NDK 28.2 and does not compile
# with NDK 30's headers. Set JITTER_NDK if NDK 28.2 is not in the usual place.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${1:?supply a new directory}
ndk=${JITTER_NDK:-$HOME/Android/Sdk/ndk/28.2.13676358}
glslc=$ndk/shader-tools/linux-x86_64/glslc
mkdir -p "$(dirname "$out")"
mkdir "$out" "$out/include" "$out/gen" "$out/spv_tests"
cp -r "$ndk/toolchains/llvm/prebuilt/linux-x86_64/sysroot/usr/include/"{vulkan,vk_video} "$out/include/"
for shader in geom.vert geom.frag deferred.vert deferred.frag hud.vert hud.frag hud_ldr.frag; do
    "$glslc" --target-env=vulkan1.2 -O -mfmt=num -o "$out/gen/$shader.inc" "$here/harness/$shader"
done
"$glslc" --target-env=vulkan1.0 -O -fshader-stage=vert -o "$out/spv_tests/vk10_basic.vert.in.spv" - <<'GLSL'
#version 450
layout(location = 0) in vec3 p;
layout(push_constant) uniform PC { mat4 mvp; } pc;
void main() { gl_Position = pc.mvp * vec4(p, 1.0); }
GLSL
cat > "$out/VkLayer_thor_jitter_trial.json" <<'JSON'
{
  "file_format_version": "1.2.0",
  "layer": {
    "name": "VK_LAYER_THOR_jitter_trial",
    "type": "GLOBAL",
    "library_path": "./libVkLayer_thor_jitter_trial.so",
    "api_version": "1.4.335",
    "implementation_version": "1",
    "description": "Sub-pixel jitter injection trial"
  }
}
JSON
