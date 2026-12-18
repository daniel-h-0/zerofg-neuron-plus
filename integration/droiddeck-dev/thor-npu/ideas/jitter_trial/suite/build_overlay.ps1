#Requires -Version 7.0
# Build only droiddeckwayland. Both input checkouts are read via git archive.
param(
    [Parameter(Mandatory)][string]$DroidDeck,
    [Parameter(Mandatory)][string]$ZeroFG,
    [Parameter(Mandatory)][string]$OutputRoot,
    [Parameter(Mandatory)][string]$Reference,
    [Parameter(Mandatory)][string]$Runtime,
    [string]$Ndk='28.2.13676358',
    [ValidateSet('c83d4bc','8283f43')][string]$BaseRevision='c83d4bc',
    [int]$Jobs=6,
    [switch]$ZeroLab,
    [switch]$DroidDeckLab
)
$ErrorActionPreference='Stop'
$ws=(Resolve-Path "$PSScriptRoot\..\..\..\..\..").Path
. "$ws\scripts\android_build_toolchain.ps1"
$sdk=Resolve-AndroidSdk -AndroidSdk ''
. "$ws\scripts\workspace_runtime.ps1"
$python=Resolve-WorkspacePython
$nd="$sdk/ndk/$Ndk"
$llvm="$nd/toolchains/llvm/prebuilt/windows-x86_64/bin"
$out=(Resolve-Path -LiteralPath $OutputRoot).Path
$root=Join-Path $out 'native'
$dirs=[IO.Path]::GetRelativePath($ws,$root).Replace('\','/')
if (!$dirs.StartsWith('staging/') -or (Test-Path -LiteralPath $root)) { throw 'Use a fresh native directory in staging' }
$ref=(Resolve-Path -LiteralPath $Reference).Path
$runtimePath=(Resolve-Path -LiteralPath $Runtime).Path
$ddPin=@{
    'c83d4bc'='c83d4bcec255bae98a2754b84294507ee485f8cd'
    '8283f43'='8283f43c2b4d7b720fcc297f1aaa44441c1db517'
}[$BaseRevision]
$fgSpec=Get-Content -LiteralPath "$PSScriptRoot/droiddeck/gpu/zerofg.json" -Raw | ConvertFrom-Json
$fgPin=$fgSpec.revision
# Worktrees and bare mirrors are equivalent. A partial clone must not
# trigger a promisor download while assembling the reviewed sources.
$archiveFlags=@('--no-lazy-fetch','--no-replace-objects','-c','core.autocrlf=false')
foreach ($revision in $fgPin,$fgSpec.directRgba8) {
    & git @archiveFlags -C $ZeroFG cat-file -e "$revision^{commit}" 2>$null
    if ($LASTEXITCODE) {
        throw "Missing local ZeroFG commit $revision. Supply both reviewed commits listed in droiddeck/gpu/zerofg.json. The build does not fetch them."
    }
}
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
Export-NativeSources $ZeroFG $fgPin 'zfg' @('.')
# Backport only the six inputs of ZeroFG PR 6. A later upstream merge
# removed RC7, whose public symbols are still in the stock DroidDeck ABI.
$directInputs=@($fgSpec.inputs.PSObject.Properties.Name) + 'src/df/df_context.cc'
& git @archiveFlags -C $ZeroFG archive --format=tar -o "$root/direct.tar" $fgSpec.directRgba8 -- @directInputs
if ($LASTEXITCODE) { throw "Missing ZeroFG direct output revision $($fgSpec.directRgba8)" }
& tar -xf "$root/direct.tar" -C "$root/zfg"
if ($LASTEXITCODE) { throw 'Direct RGBA8 source extraction failed' }
if ((Get-FileHash -LiteralPath "$root/zfg/src/df/df_context.cc").Hash.ToLowerInvariant() -cne $fgSpec.unpatched) {
    throw 'Unexpected unpatched ZeroFG dense flow'
}
foreach ($file in $fgSpec.inputs.PSObject.Properties) {
    $actual=(Get-FileHash -LiteralPath "$root/zfg/$($file.Name)").Hash.ToLowerInvariant()
    if ($actual -cne $file.Value) { throw "Unexpected ZeroFG input $($file.Name)" }
}
# The final block search reads clean_ before RecordPicturePart clears it
# with a transfer. Use the same reviewed dependency in the APK and its probe.
$fgPatch="$PSScriptRoot/droiddeck/gpu/zerofg-1e4b887c-clean-sync.patch"
$fgPatchId=(Get-FileHash -LiteralPath $fgPatch).Hash.ToLowerInvariant()
if ($fgPatchId -cne $fgSpec.zeroFgPatch) {
    throw 'unexpected ZeroFG barrier patch'
}
& git -c core.autocrlf=false -c core.eol=lf -C "$root/zfg" --git-dir=.git --work-tree=. apply --no-index $fgPatch
if ($LASTEXITCODE) { throw 'ZeroFG cleanup barrier patch failed' }
$denseFlowId=(Get-FileHash -LiteralPath "$root/zfg/src/df/df_context.cc").Hash.ToLowerInvariant()
if ($denseFlowId -cne $fgSpec.denseFlow) {
    throw 'unrecognized ZeroFG dense flow source after applying patch'
}
$patch="$c/droiddeck-c83d4bc-jitter-sr.patch"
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
$files=@(Get-ChildItem $c -Filter '*.h' -File) + @(Get-Item "$c/framegen_neuron.cpp",
    "$j/npu_sr/zsr_npu_proto.h","$j/jitter_shm.h","$ws/tools/thor-npu/zerofg/bench/resident/present/link/inline.h",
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
    & $python -X utf8 "$PSScriptRoot/droiddeck/native.py" $src @options
    if ($LASTEXITCODE) { throw 'private worker integration failed' }
    & "$llvm/clang++.exe" --target=aarch64-linux-android33 -std=c++20 -O3 -fPIE -pie -static-libstdc++ -DZERO_CHECK -DDD_ZERO_PRIVATE=1 "-I$src" "$PSScriptRoot/pair_probe.cpp" "$src/libzfn.a" -landroid -llog -ldl -o "$root/libzerocheck.so"
    if ($LASTEXITCODE) { throw 'private worker test build failed' }
}
# CMake configures XR siblings. Only the unrelated Wayland target is built.
'add_library(OpenXR::openxr_loader INTERFACE IMPORTED)' | Set-Content "$root/OpenXRConfig.cmake"
& cmake -G 'MinGW Makefiles' -S "$root/dd/$cpp" -B "$root/build" "-DCMAKE_MAKE_PROGRAM=$nd/prebuilt/windows-x86_64/bin/make.exe" `
    "-DCMAKE_TOOLCHAIN_FILE=$nd/build/cmake/android.toolchain.cmake" -DANDROID_PLATFORM=android-26 -DANDROID_ABI=arm64-v8a `
    -DANDROID_STL=c++_shared "-DDROIDDECK_ZERO_PRIVATE=$privateWorkers" -DCMAKE_BUILD_TYPE=RelWithDebInfo -DDROIDDECK_FRAME_ACQUIRE_PROBE=ON `
    -DZEROFG_DF_DIRECT_RGBA8=ON "-DOpenXR_DIR=$root" "-DFETCHCONTENT_SOURCE_DIR_ZEROFG=$root/zfg" -DFETCHCONTENT_FULLY_DISCONNECTED=ON
if($LASTEXITCODE){throw 'configure failed'}
if (!(Select-String -Quiet -LiteralPath "$root/build/CMakeCache.txt" -Pattern '^ZEROFG_DF_DIRECT_RGBA8:BOOL=ON$')) {
    throw 'ZeroFG direct RGBA8 option unavailable'
}
& cmake --build "$root/build" --target droiddeckwayland --parallel $Jobs
if($LASTEXITCODE){throw 'native build failed'}
$lib="$root/libdroiddeckwayland.so"
& "$llvm/llvm-strip.exe" --strip-unneeded "$root/build/waylandcomp/libdroiddeckwayland.so" -o $lib
if($LASTEXITCODE){throw 'strip failed'}
& $python -X utf8 "$ws/tools/thor-npu/droiddeck/compare_lib.py" --stock --reference $ref --runtime $runtimePath --candidate $lib --nm "$llvm/llvm-nm.exe" --readelf "$llvm/llvm-readelf.exe"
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
[ordered]@{
    droiddeck=$ddPin
    zerofg=$fgPin
    directRgba8=$fgSpec.directRgba8
    denseFlow=$denseFlowId
    zeroFgPatch=$fgPatchId
    ndk=$Ndk
    reference=(Get-FileHash $ref).Hash.ToLowerInvariant()
    runtime=(Get-FileHash $runtimePath).Hash.ToLowerInvariant()
    compositor=(Get-FileHash $lib).Hash.ToLowerInvariant()
    pairCheck=if ($ZeroLab -or $DroidDeckLab) { (Get-FileHash "$root/libzerocheck.so").Hash.ToLowerInvariant() } else { $null }
    zeroLab=[bool]$ZeroLab
    droidDeckLab=[bool]$DroidDeckLab
    overlay=$inputs
} | ConvertTo-Json -Depth 4 | Set-Content "$root/build.json"
Get-FileHash $lib
