#Requires -Version 7.0
# Compile and stage the private offscreen replay only. No device connection or driver is included.
param([Parameter(Mandatory)][string]$Kit,
      [Parameter(Mandatory)][string]$Output,
      [string]$Sdk=$env:ANDROID_HOME,
      [string]$Ndk='28.2.13676358')
$ErrorActionPreference='Stop'
if (-not $Sdk) { throw 'Set ANDROID_HOME or pass -Sdk' }
. "$PSScriptRoot/../../app/gpu/ndk_host.ps1"
$tools=Get-ZeroNdkHost "$Sdk/ndk/$Ndk"
$bin=$tools.Bin
$native=(Resolve-Path "$Kit/native").Path
$driver="$native/build/adrenotools"
$src="$native/dd/app/src/main/cpp/waylandcomp/src"
New-Item -ItemType Directory -Force -Path "$Output/driver"|Out-Null
$out=(Resolve-Path $Output).Path
$opts=@('--target=aarch64-linux-android33','-fPIE','-O2',"-I$src")
& "$bin/clang$($tools.Exe)" @opts -c "$src/vk_loader.c" -o "$out/vk_loader.o"
if($LASTEXITCODE){throw 'DD Vulkan loader compile failed'}
& "$bin/clang++$($tools.Exe)" @opts -std=c++17 -DRESOLVE_TURNIP -static-libstdc++ -pie "$PSScriptRoot/replay.cpp" `
    "$out/vk_loader.o" "$driver/libadrenotools.a" "$driver/lib/linkernsbypass/liblinkernsbypass.a" `
    -ldl -llog -landroid -o "$out/replay"
if($LASTEXITCODE){throw 'Android replay compile failed'}
Copy-Item -LiteralPath "$bin/../sysroot/usr/lib/aarch64-linux-android/libc++_shared.so" -Destination "$out/driver"
foreach($name in 'libmain_hook.so','libhook_impl.so','libkgsl_priority_hook.so'){
    Copy-Item -LiteralPath "$driver/src/hook/$name" -Destination "$out/driver"
}
