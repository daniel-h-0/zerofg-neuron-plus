#Requires -Version 7.0
# Use build_overlay's exact sources. Only the config path and service transport change.
param([Parameter(Mandatory)][string]$OutputRoot,[string]$Ndk='28.2.13676358',[switch]$DirectCells,[string]$Sdk=$env:ANDROID_HOME)
$ErrorActionPreference='Stop'
if (!$Sdk) {throw 'Set ANDROID_HOME or pass -Sdk'}
. "$PSScriptRoot/../app/gpu/ndk_host.ps1"
$tools=Get-ZeroNdkHost "$sdk/ndk/$Ndk"
$bin=$tools.Bin; $exe=$tools.Exe
$out=(Resolve-Path $OutputRoot).Path
$v="$out/native/dd/app/src/main/cpp/waylandcomp/src"
$a="$out/native/build/adrenotools"
$stage="$out/replay"
New-Item -ItemType Directory -Force -Path $stage | Out-Null
$jobs=if($env:THOR_JOBS){[int]$env:THOR_JOBS}else{1}
. "$PSScriptRoot/turnip_hooks.ps1"
$hooks=@(Get-ZeroTurnipHooks "$out/native/build")
& cmake --build "$out/native/build" --target @hooks -j $jobs
if($LASTEXITCODE){throw 'build driver hooks'}
Copy-Item -LiteralPath "$bin/../sysroot/usr/lib/aarch64-linux-android/libc++_shared.so" -Destination $stage
# The replay uses private launch descriptors rather than a modified copy of the renderer.
$opts=@('--target=aarch64-linux-android33','-ffunction-sections','-fdata-sections','-fPIE','-O3',
    '-DDD_ZERO_REPLAY=1',"-I$v","-I$v/../generated","-I$v/../prebuilt/include","-I$v/../../shaders","-I$v/../../adrenotools/include","-I$v/../../framegen")
# Replay-only opt-in. The app and ordinary replay keep image uploads.
if($DirectCells){
    if(!(Test-Path -LiteralPath "$v/jsr_r8.h")){throw 'Build a fresh overlay with the direct R8 replay sources'}
    $opts+='-DZERO_HTP_DIRECT_R8=1'
}
$opts+='-DZERO_TRACE_PAIR=1'
$objects=@()
foreach($source in "$PSScriptRoot/turnip_replay.c","$v/vk_loader.c","$PSScriptRoot/turnip_replay.cpp","$v/framegen_neuron.cpp"){
    $obj="$stage/$([IO.Path]::GetFileName($source)).o"
    if($source.EndsWith('.cpp')){& "$bin/clang++$exe" @opts -std=c++20 -c $source -o $obj}
    else{& "$bin/clang$exe" @opts -c $source -o $obj}
    if($LASTEXITCODE){throw "compile $source"}
    $objects+=$obj
}
& "$bin/clang++$exe" --target=aarch64-linux-android33 '-Wl,--gc-sections' -static-libstdc++ -pie @objects "$out/neuron_fg/libzfn.a" "$a/libadrenotools.a" "$a/lib/linkernsbypass/liblinkernsbypass.a" -landroid -llog -ldl -lnativewindow -o "$out/turnip_replay"
if($LASTEXITCODE){throw 'link replay'}
