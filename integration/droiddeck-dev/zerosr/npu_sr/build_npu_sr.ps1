#Requires -Version 7.0
<#
.SYNOPSIS
    Build zsr_npud (Hexagon v73 QNN HTP ZeroSR15/ZeroSR20 daemon) + edge-border
    libthor_npu_selftest.so + 8-bit ZeroSR15/ZeroSR20 plans into staging\jitter_trial\npu_sr.
#>
param(
    [string]$Ndk = '28.2.13676358',
    [string]$OutputRoot = ''
)
$ErrorActionPreference = 'Stop'
$ws = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $PSScriptRoot))))
. (Join-Path $ws 'scripts\android_build_toolchain.ps1')
. (Join-Path $ws 'scripts\workspace_runtime.ps1')
$AndroidSdk = Resolve-AndroidSdk -AndroidSdk ''
$python = Resolve-WorkspacePython
$qairt = Join-Path $ws 'staging\qairt\sdk\qairt\2.52.0.261104'
$jni = Join-Path $qairt 'share\QNN\converter\jni'
$clangxx = Join-Path $AndroidSdk "ndk\$Ndk\toolchains\llvm\prebuilt\windows-x86_64\bin\clang++.exe"
if (!$OutputRoot) { $OutputRoot = Join-Path $ws 'staging\jitter_trial' }
$out = [IO.Path]::GetFullPath((Join-Path $OutputRoot 'npu_sr'))
New-Item -ItemType Directory -Force -Path $out | Out-Null

# 1. Build zsr_npud
$bin = Join-Path $out 'zsr_npud'
& $clangxx --target=aarch64-linux-android33 -std=c++17 -O3 -fPIE -pie -fexceptions -frtti -static-libstdc++ `
    -Wall -Wno-unused-function -Wno-c99-designator -Wno-reorder-init-list -Wno-missing-field-initializers `
    -I (Join-Path $qairt 'include\QNN') -I $jni -I $PSScriptRoot `
    -o $bin (Join-Path $PSScriptRoot 'zsr_npud.cpp') -ldl
if ($LASTEXITCODE -ne 0) { throw 'zsr_npud build failed' }
Write-Output "Built $bin ($((Get-Item $bin).Length) B)"

# 2. Ensure edge-border libthor_npu_selftest.so
$stSo = Join-Path $out 'libthor_npu_selftest.so'
if (-not (Test-Path -LiteralPath $stSo)) {
    $sources = @(
        (Join-Path $ws 'tools\thor-npu\selftest\selftest_model.cpp'),
        (Join-Path $jni 'QnnModel.cpp'), (Join-Path $jni 'QnnWrapperUtils.cpp'), (Join-Path $jni 'linux\QnnModelPal.cpp')
    )
    & $clangxx --target=aarch64-linux-android33 -std=c++17 -O2 -fPIC -shared -fexceptions -frtti -fvisibility=hidden -static-libstdc++ `
        '-DQNN_API=__attribute__((visibility("default")))' -Wno-c99-designator -Wno-reorder-init-list `
        -I (Join-Path $qairt 'include\QNN') -I $jni -o $stSo @sources
    if ($LASTEXITCODE -ne 0) { throw 'libthor_npu_selftest.so build failed' }
    Write-Output "Built $stSo ($((Get-Item $stSo).Length) B)"
}

# 3. Ensure 8-bit ZeroSR15 & ZeroSR20 plans
$env:OPENBLAS_NUM_THREADS = '1'
if (-not (Test-Path -LiteralPath (Join-Path $out 'zerosr15\plan.txt'))) {
    & $python -X utf8 -I (Join-Path $ws 'tools\thor-npu\ideas\neural_upscale\direct15\quantize.py') (Join-Path $out 'zerosr15') | Out-Null
    if ($LASTEXITCODE) { throw 'ZeroSR15 conversion failed' }
}
if (-not (Test-Path -LiteralPath (Join-Path $out 'zerosr20\plan.txt'))) {
    & $python -X utf8 -I (Join-Path $ws 'tools\thor-npu\ideas\neural_upscale\direct15\quantize.py') (Join-Path $out 'zerosr20') --height 540 | Out-Null
    if ($LASTEXITCODE) { throw 'ZeroSR20 conversion failed' }
}
Write-Output "ZeroSR15 + ZeroSR20 QNN HTP bundle ready at $out"
