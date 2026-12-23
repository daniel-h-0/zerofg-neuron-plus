#Requires -Version 7.0
# Build after build_neuron_fg.ps1 and build_npu_sr.ps1 in the same output root.
param(
    [Parameter(Mandatory)][string]$OutputRoot,
    [string]$Ndk='28.2.13676358'
)
$ErrorActionPreference='Stop'
$ws=(Resolve-Path "$PSScriptRoot\..\..\..\..\..").Path
. "$ws\scripts\android_build_toolchain.ps1"
$sdk=Resolve-AndroidSdk -AndroidSdk ''
$compiler=Join-Path $sdk "ndk\$Ndk\toolchains\llvm\prebuilt\windows-x86_64\bin\clang++.exe"
$out=(Resolve-Path $OutputRoot).Path
$link="$ws\tools\thor-npu\zerofg\bench\resident\present\link"
& $compiler --target=aarch64-linux-android33 -std=c++20 -O3 -Wall -Wextra -Werror -fPIE -pie -static-libstdc++ -I $link -I "$PSScriptRoot\..\npu_sr" "$PSScriptRoot\pair_probe.cpp" "$out\neuron_fg\libzfn.a" -landroid -llog -o "$out\pair_probe"
if ($LASTEXITCODE) { throw 'pair_probe build failed' }
