#Requires -Version 7.0
# Offline only. Build a process-local, single-instance renderer using the
# existing private suite kit. The driver itself is never copied or bundled.
param([Parameter(Mandatory)][string]$Kit,
      [Parameter(Mandatory)][string]$LayerBuild,
      [Parameter(Mandatory)][string]$Output,
      [string]$Ndk)
$ErrorActionPreference='Stop'
if (Test-Path -LiteralPath $Output) { throw 'Choose a fresh build directory' }
$ws=(Resolve-Path "$PSScriptRoot/../../../../..").Path
. "$ws/scripts/android_build_toolchain.ps1"
$sdk=Resolve-AndroidSdk -AndroidSdk ''
if (-not $Ndk) {
    $Ndk=(Get-Content -LiteralPath "$ws/config/thor_droiddeck_npu.json" -Raw | ConvertFrom-Json).build.ndk
}
$bin="$sdk/ndk/$Ndk/toolchains/llvm/prebuilt/windows-x86_64/bin"
$native=(Resolve-Path "$Kit/native").Path
$driver="$native/build/adrenotools"
$src="$native/dd/app/src/main/cpp/waylandcomp/src"
$build=(Resolve-Path $LayerBuild).Path
$layer=(Resolve-Path "$build/out/jitter-trial-android-bionic-aarch64/libVkLayer_thor_jitter_trial.so").Path
New-Item -ItemType Directory -Path "$Output/bundle/driver" -Force | Out-Null
$out=(Resolve-Path $Output).Path
$opts=@('--target=aarch64-linux-android33','-fPIE','-O2',"-I$src","-I$build/build/gen","-I$build/build/include")
& "$bin/clang.exe" @opts -c "$src/vk_loader.c" -o "$out/vk_loader.o"
if ($LASTEXITCODE) { throw 'DD Vulkan loader compile failed' }
& "$bin/clang.exe" @opts -DJITTER_TEST_CHAIN -std=c11 -Wall -Werror -c "$PSScriptRoot/../harness/jitter_harness.c" -o "$out/harness.o"
if ($LASTEXITCODE) { throw 'Renderer compile failed' }
& "$bin/clang.exe" @opts -std=c11 -Wall -Werror -c "$PSScriptRoot/test_chain.c" -o "$out/chain.o"
if ($LASTEXITCODE) { throw 'Layer link adapter compile failed' }
& "$bin/clang++.exe" @opts -static-libstdc++ -pie "$out/harness.o" "$out/chain.o" "$out/vk_loader.o" `
    "$driver/libadrenotools.a" "$driver/lib/linkernsbypass/liblinkernsbypass.a" `
    -ldl -llog -landroid -lm -o "$out/bundle/render"
if ($LASTEXITCODE) { throw 'Renderer link failed' }
# Keep the standalone CPU check outside the GPU bundle.
& "$bin/clang.exe" @opts -std=c11 -O3 -Wall -Werror -pie "$PSScriptRoot/cost_test.c" -o "$out/cost"
if ($LASTEXITCODE) { throw 'Injector CPU check compile failed' }
Copy-Item -LiteralPath $layer -Destination "$out/bundle"
Copy-Item -LiteralPath "$bin/../sysroot/usr/lib/aarch64-linux-android/libc++_shared.so" -Destination "$out/bundle/driver"
foreach ($name in 'libmain_hook.so','libhook_impl.so','libkgsl_priority_hook.so') {
    Copy-Item -LiteralPath "$driver/src/hook/$name" -Destination "$out/bundle/driver"
}
$script=(Get-Content -LiteralPath "$PSScriptRoot/mini.sh" -Raw).Replace("`r","")
[IO.File]::WriteAllText("$out/bundle/mini.sh",$script,[Text.UTF8Encoding]::new($false))
Write-Host "Prepared $out/bundle. Supply a private copy of libvulkan_freedreno.so in driver/."
