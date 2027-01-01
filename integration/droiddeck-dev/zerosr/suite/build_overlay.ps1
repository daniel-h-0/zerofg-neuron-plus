#Requires -Version 7.0
# Build only droiddeckwayland. Both input checkouts are read via git archive.
param(
    [Parameter(Mandatory)][string]$DroidDeck,
    [Parameter(Mandatory)][string]$ZeroFG,
    [Parameter(Mandatory)][string]$OutputRoot,
    [Parameter(Mandatory)][string]$Reference,
    [Parameter(Mandatory)][string]$Runtime,
    [string]$Ndk='28.2.13676358',
    [ValidateSet('c83d4bc','8283f43','0525a46','2943af0','cc7a51d','5e3228a')][string]$BaseRevision='c83d4bc',
    [int]$Jobs=6,
    [switch]$FromExport,
    [switch]$SrDriverCache=($env:ZERO_SR_DRIVER_CACHE -ceq '1'),
    [switch]$SrLazyFallback=($env:ZERO_SR_LAZY_FALLBACK -ceq '1'),
    [switch]$GpuPacedGroups=($env:ZERO_GPU_PACED_GROUPS -ceq '1'),
    [switch]$GpuFastDrop=($env:ZERO_GPU_FAST_DROP -ceq '1'),
    [switch]$GpuContinuedTurns=($env:ZERO_GPU_CONTINUED_TURNS -ceq '1'),
    [switch]$GpuCameraTurn=($env:ZERO_GPU_CAMERA_TURN -ceq '1'),
    [switch]$GpuDispatch=($env:ZERO_GPU_DISPATCH -ceq '1'),
    [switch]$ZeroLab,
    [switch]$DroidDeckLab,
    [string]$Sdk=$env:ANDROID_HOME
)
$ErrorActionPreference='Stop'
foreach ($key in 'ZERO_SR_DRIVER_CACHE','ZERO_SR_LAZY_FALLBACK') {
    $setting = [Environment]::GetEnvironmentVariable($key)
    if ($null -ne $setting -and $setting -cnotin @('0','1')) { throw "$key must be 0 or 1" }
}
if (($SrDriverCache -or $SrLazyFallback) -and !($ZeroLab -or $DroidDeckLab)) {
    throw 'SR startup trials require the standalone or Lab app build'
}
if ($GpuContinuedTurns) {
    if ($GpuCameraTurn) { throw 'Select either GpuCameraTurn or GpuContinuedTurns' }
    if ($BaseRevision -notin @('5e3228a','cc7a51d')) {
        throw 'Continued turns require the GPU dispatch trial on 5e3228a or cc7a51d'
    }
    $GpuDispatch=$true
}
if ($GpuPacedGroups) { $GpuFastDrop=$true }
if ($GpuFastDrop) {
    if ($GpuCameraTurn -or $BaseRevision -notin @('5e3228a','cc7a51d')) {
        throw 'Fast drop requires the GPU dispatch trial on 5e3228a or cc7a51d without GpuCameraTurn'
    }
    $GpuDispatch=$true
}
# The private repository contains the integration, a verified inline client
# and the ABI reader. It has no device config, host launcher or Thor scripts.
if ($FromExport) {
    if (!$IsLinux) { throw 'The standalone export build requires Linux' }
    $exportRoot=(Resolve-Path "$PSScriptRoot/../..").Path
    if (!(Test-Path -LiteralPath "$exportRoot/EXPORT.json" -PathType Leaf)) { throw 'Missing development export' }
    if (!$Sdk) { throw 'Set ANDROID_HOME or pass -Sdk' }
    $python=(Get-Command python3 -CommandType Application -TotalCount 1).Source
    $abiReader="$exportRoot/droiddeck/compare_lib.py"
} else {
    $ws=(Resolve-Path "$PSScriptRoot/../../../..").Path
    . "$ws/scripts/android_build_toolchain.ps1"
    $sdk=Resolve-AndroidSdk -AndroidSdk $Sdk
    . "$ws/scripts/workspace_runtime.ps1"
    $python=Resolve-WorkspacePython
    $abiReader="$ws/tools/thor-npu/droiddeck/compare_lib.py"
}
if (!(Test-Path -LiteralPath $abiReader -PathType Leaf)) { throw 'Missing ABI reader' }
$nd="$sdk/ndk/$Ndk"
. "$PSScriptRoot/../app/gpu/ndk_host.ps1"
$tools = Get-ZeroNdkHost $nd
$llvm = $tools.Bin
$out=(Resolve-Path -LiteralPath $OutputRoot).Path
$root=Join-Path $out 'native'
if ($FromExport) {
    if ([IO.Path]::GetFileName($out) -cne 'staging') { throw 'Use a fresh staging directory' }
    $inline="$out/neuron_fg/inline.h"
} else {
    $dirs=[IO.Path]::GetRelativePath($ws,$root).Replace('\','/')
    if (!$dirs.StartsWith('staging/')) { throw 'Use a fresh native directory in staging' }
    $inline="$ws/tools/thor-npu/zerofg/bench/resident/present/link/inline.h"
}
if (Test-Path -LiteralPath $root) { throw 'Use a fresh native directory in staging' }
$ref=(Resolve-Path -LiteralPath $Reference).Path
$runtimePath=(Resolve-Path -LiteralPath $Runtime).Path
$ddPin=@{
    'c83d4bc'='c83d4bcec255bae98a2754b84294507ee485f8cd'
    '8283f43'='8283f43c2b4d7b720fcc297f1aaa44441c1db517'
    '0525a46'='0525a46d8eb4df9b10d03578eccd6841c9b34ed5'
    '2943af0'='2943af017cfa683e311a07a18f1fa28de286c393'
    '5e3228a'='5e3228af77cc7fc44613ee531684f6df3db63348'
    'cc7a51d'='cc7a51d9788b640994cb42225d4af02f3749cba1'
}[$BaseRevision]
$archiveFlags=@('--no-lazy-fetch','--no-replace-objects','-c','core.autocrlf=false')
$cpp='app/src/main/cpp'
$src="$root/dd/$cpp/waylandcomp/src"
$j=(Resolve-Path "$PSScriptRoot/..").Path
$c="$j/compositor"
function Export-NativeSources($Repo,$Pin,$Name,$Parts) {
    New-Item -ItemType Directory -Path "$root/$Name" | Out-Null
    & git @archiveFlags -C $Repo archive --format=tar -o "$root/$Name.tar" $Pin -- @Parts
    if($LASTEXITCODE){throw "Missing $Name source revision $Pin"}
    & tar -xf "$root/$Name.tar" -C "$root/$Name"
    if($LASTEXITCODE){throw "archive extraction failed: $Name"}
}
Export-NativeSources $DroidDeck $ddPin 'dd' @($cpp,'tools/upscale','tools/vr/src','tools/gpuload/src','xr-core/src/main/cpp')
# The compositor and Checks use the same pinned, offline export on every host.
$fgArgs=@($ZeroFG,"$root/zfg")
if ($GpuContinuedTurns) {
    $fgArgs=@('--gpu-continued-turns')+$fgArgs
} elseif ($GpuCameraTurn) {
    $GpuDispatch=$true
    $fgArgs=@('--gpu-camera-turn')+$fgArgs
} elseif ($GpuDispatch) { $fgArgs=@('--gpu-dispatch')+$fgArgs }
$fgJson=& $python -X utf8 "$PSScriptRoot/../app/gpu/export_zerofg.py" @fgArgs
if ($LASTEXITCODE) { throw 'ZeroFG export failed' }
$fgSpec=$fgJson | ConvertFrom-Json
# 8283f43 shares the hooks of c83d4bc (compositor_patch in prepare.py).
$hooks=if ($BaseRevision -ceq '8283f43') { 'c83d4bc' } else { $BaseRevision }
$patch="$c/droiddeck-$hooks-jitter-sr.patch"
# A source archive may live inside a different Git checkout. Do not let
# Git silently skip every hunk by rebasing paths onto that parent.
$apply=@('-C',"$root/dd",'--git-dir=.git','--work-tree=.','apply','--no-index')
& git @apply --check $patch
if($LASTEXITCODE){throw 'compositor patch check failed'}
& git @apply $patch
if($LASTEXITCODE){throw 'compositor patch failed'}
if(![IO.File]::ReadAllText("$src/effects_chain.c").Contains('#include "jitter_sr_hook.h"') -or
   ![IO.File]::ReadAllText("$src/../CMakeLists.txt").Contains('src/framegen_neuron.cpp') -or
   ![IO.File]::ReadAllText("$src/vk_present.c").Contains('vkp_effects_input_complete(cmd)')){
    throw 'missing Zero compositor hooks after applying patch'
}
if ($GpuFastDrop) {
    $plannerArgs=@($out)
    if ($GpuPacedGroups) { $plannerArgs+=@('--paced') }
    $plannerPin=& $python -X utf8 "$PSScriptRoot/../app/gpu/fast_drop.py" @plannerArgs
    if ($LASTEXITCODE -or $plannerPin -cnotmatch '^[0-9a-f]{64}$') { throw 'GPU planner integration failed' }
}
$files=@(Get-ChildItem $c -Filter '*.h' -File) + @(Get-Item "$c/framegen_neuron.cpp",
    "$j/npu_sr/zsr_npu_proto.h","$j/layer/jitter_shm.h",$inline,
    "$out/neuron_fg/libzfn.a")
foreach($file in $files){
    if(Test-Path -LiteralPath "$src/$($file.Name)"){throw "duplicate $file"}
    Copy-Item -LiteralPath $file.FullName -Destination $src
}
if (!(Test-Path -LiteralPath "$src/zero_timeline.h" -PathType Leaf)) {throw 'missing ZeroSR timeline helper'}
$privateWorkers=if ($ZeroLab -or $DroidDeckLab) { 'ON' } else { 'OFF' }
if ($ZeroLab -or $DroidDeckLab) {
    if ($ZeroLab -and $DroidDeckLab) { throw 'Choose standalone or DroidDeck Lab, not both' }
    $options = @()
    if ($DroidDeckLab) { $options += '--lab' }
    if ($SrDriverCache) { $options += '--sr-driver-cache' }
    if ($SrLazyFallback) { $options += '--sr-lazy-fallback' }
    & $python -X utf8 "$PSScriptRoot/../app/native.py" $src @options
    if ($LASTEXITCODE) { throw 'private worker integration failed' }
    & "$llvm/clang++$($tools.Exe)" --target=aarch64-linux-android33 -std=c++20 -O3 -fPIE -pie -static-libstdc++ -DZERO_CHECK -DDD_ZERO_PRIVATE=1 "-I$src" "$PSScriptRoot/pair_probe.cpp" "$src/libzfn.a" -landroid -llog -ldl -o "$root/libzerocheck.so"
    if ($LASTEXITCODE) { throw 'private worker test build failed' }
    & "$llvm/llvm-strip$($tools.Exe)" --strip-unneeded "$root/libzerocheck.so"
    if ($LASTEXITCODE) { throw 'private worker test strip failed' }
}
# DroidDeck compiles its Wayland library from sources that CMake downloads. This
# build is offline and doesn't ship that library: link with the one in the app.
$wayland="$src/../wayland-server/CMakeLists.txt"
if (Test-Path -LiteralPath $wayland) {
    $linked=Join-Path (Split-Path $ref) 'libwayland-server.so'
    if (!(Test-Path -LiteralPath $linked -PathType Leaf)) { throw "Missing $linked from DroidDeck's APK" }
    @('add_library(wayland-server SHARED IMPORTED GLOBAL)',
      "set_target_properties(wayland-server PROPERTIES IMPORTED_LOCATION `"$($linked.Replace('\','/'))`")") |
        Set-Content -LiteralPath $wayland
}
# CMake configures XR siblings. Only the unrelated Wayland target is built.
'add_library(OpenXR::openxr_loader INTERFACE IMPORTED)' | Set-Content "$root/OpenXRConfig.cmake"
& cmake -G $tools.Generator -S "$root/dd/$cpp" -B "$root/build" "-DCMAKE_MAKE_PROGRAM=$($tools.Make)" `
    "-DCMAKE_TOOLCHAIN_FILE=$nd/build/cmake/android.toolchain.cmake" -DANDROID_PLATFORM=android-26 -DANDROID_ABI=arm64-v8a `
    -DANDROID_STL=c++_shared "-DDROIDDECK_ZERO_PRIVATE=$privateWorkers" -DCMAKE_BUILD_TYPE=RelWithDebInfo -DDROIDDECK_FRAME_ACQUIRE_PROBE=ON `
    -DZEROFG_DF_DIRECT_RGBA8=ON -DZEROFG_PREBUILT_SHADERS=ON "-DOpenXR_DIR=$root" "-DFETCHCONTENT_SOURCE_DIR_ZEROFG=$root/zfg" -DFETCHCONTENT_FULLY_DISCONNECTED=ON
if($LASTEXITCODE){throw 'configure failed'}
if (!(Select-String -Quiet -LiteralPath "$root/build/CMakeCache.txt" -Pattern '^ZEROFG_DF_DIRECT_RGBA8:BOOL=ON$')) {
    throw 'ZeroFG direct RGBA8 option unavailable'
}
& cmake --build "$root/build" --target droiddeckwayland --parallel $Jobs
if($LASTEXITCODE){throw 'native build failed'}
$lib="$root/libdroiddeckwayland.so"
& "$llvm/llvm-strip$($tools.Exe)" --strip-unneeded "$root/build/waylandcomp/libdroiddeckwayland.so" -o $lib
if($LASTEXITCODE){throw 'strip failed'}
& $python -X utf8 $abiReader --stock --reference $ref --runtime $runtimePath --candidate $lib --nm "$llvm/llvm-nm$($tools.Exe)" --readelf "$llvm/llvm-readelf$($tools.Exe)"
if($LASTEXITCODE){throw 'unexpected symbol or library dependency change'}
$inputs=[ordered]@{}
foreach($file in @($files) + @(Get-Item $patch)) {
    $inputs[$file.Name]=(Get-FileHash -LiteralPath $file.FullName).Hash.ToLowerInvariant()
}
if ($ZeroLab -or $DroidDeckLab) {
    foreach ($file in Get-Item "$src/zero_child.h","$src/zero_metrics.h","$src/zero_app_config.h","$PSScriptRoot/pair_probe.cpp","$PSScriptRoot/pair_check.hpp","$PSScriptRoot/private_child.hpp") {
        $inputs[$file.Name]=(Get-FileHash -LiteralPath $file.FullName).Hash.ToLowerInvariant()
    }
}
$nativeReceipt=[ordered]@{
    droiddeck=$ddPin
    zerofg=$fgSpec.zerofg
    directRgba8=$fgSpec.directRgba8
    denseFlow=$fgSpec.denseFlow
    zeroFgPatch=$fgSpec.zeroFgPatch
    ndk=$Ndk
    reference=(Get-FileHash $ref).Hash.ToLowerInvariant()
    runtime=(Get-FileHash $runtimePath).Hash.ToLowerInvariant()
    compositor=(Get-FileHash $lib).Hash.ToLowerInvariant()
    pairCheck=if ($ZeroLab -or $DroidDeckLab) { (Get-FileHash "$root/libzerocheck.so").Hash.ToLowerInvariant() } else { $null }
    zeroLab=[bool]$ZeroLab
    droidDeckLab=[bool]$DroidDeckLab
    overlay=$inputs
}
if ($GpuDispatch) { $nativeReceipt.gpuDispatch=$fgSpec.gpuDispatch }
if ($SrDriverCache) { $nativeReceipt.srDriverCache=$true }
if ($SrLazyFallback) { $nativeReceipt.srLazyFallback=$true }
$nativeReceipt.neuronPlaneImport='probed'
if ($GpuFastDrop) {
    if ((Get-FileHash "$src/framegen_zerofg.cpp").Hash.ToLowerInvariant() -cne $plannerPin) {
        throw 'GPU planner changed while building'
    }
    $nativeReceipt.gpuFastDrop=$plannerPin
    if ($GpuPacedGroups) {
        $nativeReceipt.gpuPacedGroups=(Get-FileHash "$src/framegen_engine.cpp").Hash.ToLowerInvariant()
    }
}
$nativeReceipt | ConvertTo-Json -Depth 4 | Set-Content "$root/build.json"
if ($GpuFastDrop) {
    & $python -X utf8 "$PSScriptRoot/../app/gpu/fast_drop.py" --verify-native $root
    if ($LASTEXITCODE) { throw 'Unexpected GPU planner export' }
}
if ($GpuDispatch) {
    & $python -X utf8 "$PSScriptRoot/../app/gpu/export_zerofg.py" --verify-dispatch "$root/build.json" "$root/zfg" --linked $lib --nm "$llvm/llvm-nm$($tools.Exe)"
    if ($LASTEXITCODE) { throw 'Native build lost a ZeroFG dispatch path' }
}
Get-FileHash $lib
