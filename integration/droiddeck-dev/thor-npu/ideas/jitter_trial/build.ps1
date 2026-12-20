#Requires -Version 7.0
# Builds VK_LAYER_THOR_jitter_trial for DroidDeck's game side (aarch64 glibc) and Windows x64,
# validates the aarch64 ELF form, builds test_spirv_patch.exe, and runs spirv-val checks.
# 100% offline / thorless.
param(
    [string]$WorkRoot = (Join-Path (Resolve-Path (Join-Path $PSScriptRoot '..\..\..\..')).Path 'staging\jitter_trial\build_out'),
    [string]$VcVars = 'E:\pf\vs\BuildTools\VC\Auxiliary\Build\vcvars64.bat',
    [switch]$TestSpv
)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$workspace = (Resolve-Path (Join-Path $here '..\..\..\..')).Path
. (Join-Path $workspace 'scripts\android_build_toolchain.ps1')
$sdk = Resolve-AndroidSdk -AndroidSdk ''
$ndkVersion = (Get-Content -LiteralPath (Join-Path $workspace 'config\thor_droiddeck_npu.json') -Raw | ConvertFrom-Json).build.ndk
$ndk = Join-Path $sdk "ndk\$ndkVersion"
$llvm = Join-Path $ndk 'toolchains\llvm\prebuilt\windows-x86_64\bin'
$clang = Join-Path $llvm 'clang.exe'
$readelf = Join-Path $llvm 'llvm-readelf.exe'
$strip = Join-Path $llvm 'llvm-strip.exe'
$shaderTools = Join-Path $ndk 'shader-tools\windows-x86_64'
$glslc = Join-Path $shaderTools 'glslc.exe'
$spirvVal = Join-Path $shaderTools 'spirv-val.exe'
foreach ($tool in $clang, $readelf, $strip, $glslc, $spirvVal, $VcVars) {
    if (-not (Test-Path -LiteralPath $tool)) { throw "missing: $tool" }
}

$build = Join-Path $WorkRoot 'build'
$out = Join-Path $WorkRoot 'out'
foreach ($dir in $build, $out) { if (Test-Path -LiteralPath $dir) { Remove-Item -LiteralPath $dir -Recurse -Force } }
$inc = Join-Path $build 'include'
$lin = Join-Path $out 'jitter-trial-linux-aarch64'
$bio = Join-Path $out 'jitter-trial-android-bionic-aarch64'
$win = Join-Path $out 'jitter-trial-windows-x64'
foreach ($dir in (Join-Path $inc 'vulkan'), (Join-Path $inc 'vk_video'), $lin, $bio, $win) {
    New-Item -ItemType Directory -Force -Path $dir | Out-Null
}
foreach ($sub in 'vulkan', 'vk_video') {
    Copy-Item -Path (Join-Path $ndk "toolchains\llvm\prebuilt\windows-x86_64\sysroot\usr\include\$sub\*.h") -Destination (Join-Path $inc $sub)
}

function Invoke-Tool([string]$Exe, [string[]]$Arguments) {
    $o = & $Exe @Arguments 2>&1 | Out-String
    if ($LASTEXITCODE -ne 0) { throw "$(Split-Path -Leaf $Exe) failed:`n$o" }
    if ($o.Trim()) { Write-Host $o.TrimEnd() }
}

# ---- 1. DroidDeck aarch64 glibc shared object
$imports = 'malloc', 'calloc', 'realloc', 'free', 'getenv', 'memcpy', 'memset', 'strlen', 'strcmp', 'strncmp', 'vsnprintf', 'open', 'read', 'write', 'pwrite', 'pread', 'nanosleep', 'close', 'clock_gettime', 'getpid', 'rename', 'unlink'
$exports = 'vkGetInstanceProcAddr', 'vkGetDeviceProcAddr', 'vkNegotiateLoaderLayerInterfaceVersion'
Set-Content -LiteralPath (Join-Path $build 'stub.map') -Value "GLIBC_2.17 { global: $(($imports | ForEach-Object { "$_;" }) -join ' ') local: *; };"
Set-Content -LiteralPath (Join-Path $build 'layer.map') -Value "{ global: $(($exports | ForEach-Object { "$_;" }) -join ' ') local: *; };"
$target = '--target=aarch64-linux-gnu'
Invoke-Tool $clang @($target, '-fPIC', '-shared', '-nostdlib', '-ffreestanding', '-fno-builtin', '-fuse-ld=lld', '-Wl,-soname,libc.so.6',
    "-Wl,--version-script=$(Join-Path $build 'stub.map')", (Join-Path $here 'stub_libc.c'), '-o', (Join-Path $build 'libc.so.6'))
$obj = Join-Path $build 'jitter_trial_layer.aarch64.o'
Invoke-Tool $clang @($target, '-std=c11', '-O2', '-fPIC', '-ffreestanding', '-nostdlibinc', '-fno-stack-protector', '-mno-outline-atomics',
    '-mbranch-protection=standard', '-fvisibility=hidden', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter', '-Wno-missing-field-initializers',
    '-I', $inc, '-I', $here, '-c', (Join-Path $here 'jitter_trial_layer.c'), '-o', $obj)
$so = Join-Path $lin 'libVkLayer_thor_jitter_trial.so'
Invoke-Tool $clang @($target, '-shared', '-nostdlib', '-fuse-ld=lld', '-Wl,-soname,libVkLayer_thor_jitter_trial.so',
    "-Wl,--version-script=$(Join-Path $build 'layer.map')", '-Wl,--no-undefined', '-Wl,-z,relro', '-Wl,-z,now', '-Wl,-z,noexecstack',
    '-Wl,-Bsymbolic', '-Wl,--build-id=sha1', '-Wl,--hash-style=both', $obj, (Join-Path $build 'libc.so.6'), '-o', $so)
Invoke-Tool $strip @('--strip-unneeded', $so)

# Verify aarch64 ELF hygiene (identical rigor to vrs_trial)
$header = & $readelf -h $so | Out-String
$dynamic = & $readelf -d $so | Out-String
$symbols = & $readelf --dyn-syms -W $so
$notes = & $readelf -n $so | Out-String
$segments = & $readelf -lW $so | Out-String
$versions = & $readelf -V $so | Out-String
$problems = @()
if ($header -notmatch 'Machine:\s+AArch64' -or $header -notmatch 'Type:\s+DYN') { $problems += 'not an AArch64 shared object' }
$needed = [regex]::Matches($dynamic, 'NEEDED\)\s+Shared library: \[([^\]]+)\]') | ForEach-Object { $_.Groups[1].Value }
if (($needed -join ',') -ne 'libc.so.6') { $problems += "NEEDED is [$($needed -join ', ')], want libc.so.6 alone" }
$und = @(); $defined = @()
foreach ($line in $symbols) {
    if ($line -match '^\s*\d+:\s+[0-9a-f]+\s+\d+\s+(\w+)\s+(\w+)\s+\w+\s+(\S+)\s+(\S+)') {
        $name = $Matches[4] -replace '@.*$', ''
        if ($Matches[3] -eq 'UND') { if ($name) { $und += $name } }
        elseif ($Matches[2] -in 'GLOBAL', 'WEAK') { $defined += $name }
    }
}
$extra = $und | Where-Object { $_ -notin $imports }
if ($extra) { $problems += "imports not on the list: $($extra -join ', ')" }
if ((($defined | Sort-Object) -join ',') -ne (($exports | Sort-Object) -join ',')) { $problems += "exports are [$($defined -join ', ')]" }
if ($notes -match 'Android') { $problems += 'it carries an Android note' }
if ($notes -notmatch 'AArch64 feature: BTI, PAC') { $problems += 'no BTI/PAC property note' }
if ($segments -match '\bTLS\b') { $problems += 'it has a TLS segment' }
if ($versions -notmatch 'Name: GLIBC_2\.17' -or ([regex]::Matches($versions, 'Name: GLIBC_[0-9.]+')).Count -ne 1) { $problems += 'version needs other than GLIBC_2.17' }
if ($problems) { throw "aarch64 layer check failed: $($problems -join '; ')" }
Write-Host "aarch64 glibc layer PASS: AArch64 DYN, NEEDED libc.so.6 (GLIBC_2.17), $($und.Count) imports, exports $($defined -join ' '), BTI+PAC, no TLS"

# ---- 1b. DroidDeck aarch64 Android Bionic shared object + Android Bionic jitter_harness
$bioTarget = '--target=aarch64-linux-android26'
$bioSo = Join-Path $bio 'libVkLayer_thor_jitter_trial.so'
$bioObj = Join-Path $build 'jitter_trial_layer.bionic.o'
Invoke-Tool $clang @($bioTarget, '-std=c11', '-O2', '-fPIC', '-fno-stack-protector', '-fvisibility=hidden',
    '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter', '-Wno-missing-field-initializers',
    '-I', $inc, '-I', $here, '-c', (Join-Path $here 'jitter_trial_layer.c'), '-o', $bioObj)
Invoke-Tool $clang @($bioTarget, '-shared', '-fuse-ld=lld', '-Wl,-soname,libVkLayer_thor_jitter_trial.so',
    "-Wl,--version-script=$(Join-Path $build 'layer.map')", '-Wl,--no-undefined', '-Wl,--as-needed', '-Wl,-z,relro', '-Wl,-z,now', '-Wl,-z,noexecstack',
    '-Wl,-Bsymbolic', '-Wl,--build-id=sha1', $bioObj, '-lc', '-o', $bioSo)
Invoke-Tool $strip @('--strip-unneeded', $bioSo)
$bioDyn = & $readelf -d $bioSo | Out-String
$bioNeeded = [regex]::Matches($bioDyn, 'NEEDED\)\s+Shared library: \[([^\]]+)\]') | ForEach-Object { $_.Groups[1].Value }
if (($bioNeeded -join ',') -ne 'libc.so') { throw "bionic layer NEEDED is [$($bioNeeded -join ', ')], want libc.so alone" }
Write-Host "aarch64 Bionic layer PASS: AArch64 DYN, NEEDED libc.so (Android API 26)"

# Compile shaders once for both Android Bionic and Windows harnesses
$gen = Join-Path $build 'gen'
New-Item -ItemType Directory -Force -Path $gen | Out-Null
foreach ($sh in 'geom.vert', 'geom.frag', 'deferred.vert', 'deferred.frag', 'hud.vert', 'hud.frag', 'hud_ldr.frag') {
    Invoke-Tool $glslc @('--target-env=vulkan1.2', '-O', '-mfmt=num', '-o', (Join-Path $gen "$sh.inc"), (Join-Path $here "harness\$sh"))
}
$bioHar = Join-Path $bio 'jitter_harness_android'
Invoke-Tool $clang @($bioTarget, '-std=c11', '-O2', '-fPIE', '-pie', '-Wall', '-Wno-unused-parameter', '-Wno-missing-field-initializers',
    '-I', $inc, '-I', $gen, (Join-Path $here 'harness\jitter_harness.c'), '-ldl', '-lm', '-o', $bioHar)
Invoke-Tool $strip @('--strip-unneeded', $bioHar)
Write-Host "aarch64 Bionic jitter_harness_android PASS"

# ---- 2. Windows x64 DLL + test_spirv_patch.exe + jitter_harness.exe (MSVC static CRT)
$dll = Join-Path $win 'VkLayer_thor_jitter_trial.dll'
$spvExe = Join-Path $build 'test_spirv_patch.exe'
$harExe = Join-Path $build 'jitter_harness.exe'
$cmdFile = Join-Path $build 'msvc.cmd'
$def = Join-Path $build 'layer.def'
"LIBRARY VkLayer_thor_jitter_trial`nEXPORTS`n$(($exports | ForEach-Object { "    $_" }) -join "`n")`n" | Set-Content -LiteralPath $def -Encoding ascii
@"
@echo off
call "$VcVars" >nul 2>nul || exit /b 1
cl /nologo /O2 /W4 /WX /wd4100 /D_CRT_SECURE_NO_WARNINGS /MT /LD /I "$inc" /I "$here" "$(Join-Path $here 'jitter_trial_layer.c')" /Fo"$build\\" /Fe"$dll" /link /NOLOGO /DEF:"$def" || exit /b 1
cl /nologo /O2 /W4 /WX /D_CRT_SECURE_NO_WARNINGS /MT /I "$here" "$(Join-Path $here 'test_spirv_patch.c')" /Fo"$build\\" /Fe"$spvExe" /link /NOLOGO || exit /b 1
cl /nologo /O2 /W3 /D_CRT_SECURE_NO_WARNINGS /MT /I "$inc" /I "$gen" "$(Join-Path $here 'harness\jitter_harness.c')" /Fo"$build\\" /Fe"$harExe" /link /NOLOGO || exit /b 1
"@ | Set-Content -LiteralPath $cmdFile -Encoding ascii
$o = & cmd.exe /d /c "`"$cmdFile`"" 2>&1 | Out-String
if ($LASTEXITCODE -ne 0) { throw "MSVC build failed:`n$o" }
Remove-Item -LiteralPath (Join-Path $win 'VkLayer_thor_jitter_trial.lib'), (Join-Path $win 'VkLayer_thor_jitter_trial.exp') -ErrorAction SilentlyContinue
Write-Host "Windows x64 layer + test_spirv_patch.exe + jitter_harness.exe PASS"

# ---- 3. Manifests
function Write-Manifest([string]$Folder, [string]$Library) {
    [ordered]@{ file_format_version = '1.2.0'; layer = [ordered]@{
            name = 'VK_LAYER_THOR_jitter_trial'; type = 'GLOBAL'; library_path = $Library; api_version = '1.4.335'
            implementation_version = '1'; description = 'Sub-pixel jitter injection trial (viewport, SPIR-V BDA, 1x sample_locations)' } } |
        ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $Folder 'VkLayer_thor_jitter_trial.json') -Encoding utf8NoBOM
    "mode=viewport`npattern=rgss4`nskip=swapchain,ldr,fullscreen,small`nrequire_depth=1`nrequire_depth_state=1`nw_guard=1`nlog_every=5`n" |
        Set-Content -LiteralPath (Join-Path $Folder 'jitter-trial.conf') -Encoding ascii -NoNewline
}
Write-Manifest $lin './libVkLayer_thor_jitter_trial.so'
Write-Manifest $bio './libVkLayer_thor_jitter_trial.so'
# Implicit manifest for Bionic layer directory (auto-activates only when JITTER_TRIAL_ENABLE=1)
[ordered]@{ file_format_version = '1.2.0'; layer = [ordered]@{
        name = 'VK_LAYER_THOR_jitter_trial'; type = 'GLOBAL'; library_path = './libVkLayer_thor_jitter_trial.so'; api_version = '1.4.370'
        implementation_version = '1'; description = 'Sub-pixel jitter injection trial (viewport, SPIR-V BDA, 1x sample_locations)'
        enable_environment = [ordered]@{ JITTER_TRIAL_ENABLE = '1' }
        disable_environment = [ordered]@{ JITTER_TRIAL_DISABLE = '1' } } } |
    ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $bio 'VkLayer_thor_jitter_trial_implicit.json') -Encoding utf8NoBOM
Write-Manifest $win '.\VkLayer_thor_jitter_trial.dll'

# ---- 4. Optional SPIR-V rewriter validation matrix
if ($TestSpv) {
    $spvDir = Join-Path $build 'spv_tests'
    New-Item -ItemType Directory -Force -Path $spvDir | Out-Null
    $cases = @(
        @{ name = 'vk10_basic.vert'; env = 'vulkan1.0'; valEnv = 'vulkan1.2'; expectPatch = 1; src = @'
#version 450
layout(location = 0) in vec3 p;
layout(push_constant) uniform PC { mat4 mvp; } pc;
void main() { gl_Position = pc.mvp * vec4(p, 1.0); }
'@ },
        @{ name = 'vk12_multi_ret_helper.vert'; env = 'vulkan1.2'; valEnv = 'vulkan1.2'; expectPatch = 1; src = @'
#version 450
layout(location = 0) in vec4 p;
layout(location = 0) out vec2 uv;
vec4 helper(vec4 v) { return vec4(v.xy * 0.5, v.z, v.w); }
void main() {
    uv = p.xy;
    if (p.w < 0.0) { gl_Position = vec4(0.0, 0.0, 0.0, 1.0); return; }
    gl_Position = helper(p);
}
'@ },
        @{ name = 'vk12_existing_bda.vert'; env = 'vulkan1.2'; valEnv = 'vulkan1.2'; expectPatch = 1; src = @'
#version 450
#extension GL_EXT_buffer_reference : require
layout(buffer_reference, std430) readonly buffer Vtx { vec4 pos[]; };
layout(push_constant) uniform PC { Vtx vtx; } pc;
void main() { gl_Position = pc.vtx.pos[gl_VertexIndex]; }
'@ },
        @{ name = 'vk12_fullscreen.vert'; env = 'vulkan1.2'; valEnv = 'vulkan1.2'; expectPatch = 1; src = @'
#version 450
layout(location = 0) out vec2 uv;
void main() {
    uv = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0);
}
'@ },
        @{ name = 'vk12_frag.frag'; env = 'vulkan1.2'; valEnv = 'vulkan1.2'; expectPatch = 0; src = @'
#version 450
layout(location = 0) out vec4 c;
void main() { c = vec4(1.0, 0.0, 0.0, 1.0); }
'@ },
        @{ name = 'vk12_comp.comp'; env = 'vulkan1.2'; valEnv = 'vulkan1.2'; expectPatch = 0; src = @'
#version 450
layout(local_size_x = 8, local_size_y = 8) in;
layout(set = 0, binding = 0) buffer B { uint d[]; };
void main() { d[gl_GlobalInvocationID.x] = gl_GlobalInvocationID.x; }
'@ }
    )
    foreach ($c in $cases) {
        $srcPath = Join-Path $spvDir $c.name
        $inSpv = "$srcPath.in.spv"
        $outSpv = "$srcPath.out.spv"
        Set-Content -LiteralPath $srcPath -Value $c.src -Encoding ascii
        Invoke-Tool $glslc @("--target-env=$($c.env)", '-O', $srcPath, '-o', $inSpv)
        $res = & $spvExe $inSpv $outSpv '123456780' 2>&1 | Out-String
        if ($LASTEXITCODE -ne 0) { throw "test_spirv_patch failed on $($c.name): $res" }
        Write-Host $res.TrimEnd()
        if ($res -notmatch "patched=$($c.expectPatch)") { throw "unexpected patch status on $($c.name): $res" }
        Invoke-Tool $spirvVal @("--target-env", $c.valEnv, $outSpv)
    }
    Write-Host "ALL $($cases.Count) SPIR-V rewriter tests PASSED spirv-val!"
}
