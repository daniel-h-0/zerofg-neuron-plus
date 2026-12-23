#Requires -Version 7.0
<#
.SYNOPSIS
    Build Thor's Hexagon v73 pure-integer HVX Jitter-SR + Jitter-Aware Neuron+ Motion Bridge:
      - libjitter_hvx_skel.so (Hexagon v73 128B HVX via WSL Hexagon SDK 6.4.0.2 + HEXAGON_Tools 19.0.04)
      - jitter_hvx_bench      (Android ARM64 FastRPC host benchmarker + CPU bit-exact verifier via NDK 28.2)
    Outputs to staging\jitter_trial\npu_hvx.
#>
param(
    [string]$Ndk = '28.2.13676358'
)
$ErrorActionPreference = 'Stop'
$ws = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $PSScriptRoot))))
. (Join-Path $ws 'scripts\android_build_toolchain.ps1')
$AndroidSdk = Resolve-AndroidSdk -AndroidSdk ''
$out = Join-Path $ws 'staging\jitter_trial\npu_hvx'
New-Item -ItemType Directory -Force -Path $out | Out-Null

$wslWs = '/mnt/' + $ws.Substring(0, 1).ToLower() + $ws.Substring(2).Replace('\', '/')
$wslSrc = "$wslWs/tools/thor-npu/ideas/jitter_trial/npu_hvx"
$wslRpc = "$wslWs/tools/thor-npu/flow/rpc"
$wslOut = "$wslWs/staging/jitter_trial/npu_hvx"
$wslSdk = "$wslWs/staging/hexagon_sdk/6.4.0.2/Hexagon_SDK/6.4.0.2"

# 1. Run qaic + compile libjitter_hvx_skel.so inside WSL Ubuntu-24.04
$sh = @"
set -euo pipefail
SDK="$wslSdk"
SRC="$wslSrc"
RPC="$wslRpc"
OUT="$wslOut"
TOOLS=("`$SDK"/tools/HEXAGON_Tools/*/Tools)
BIN="`${TOOLS[0]}/bin"
QURT="`$SDK/rtos/qurt/computev73/include"
INC=(-I"`$SDK/incs" -I"`$SDK/incs/stddef" -I"`$OUT" -I"`$SRC")
"`$SDK/ipc/fastrpc/qaic/Ubuntu/qaic" -mdll "`${INC[@]}" -o "`$OUT" "`$SRC/jitter_hvx.idl"
DSP=(-mv73 -G0 -fpic -O3 -D__V_DYNAMIC__ -I"`$QURT/qurt" -I"`$QURT/posix" "`${INC[@]}" -I"`$RPC")
"`$BIN/hexagon-clang" "`${DSP[@]}" -c "`$OUT/jitter_hvx_skel.c" -o "`$OUT/skel.o"
for unit in "`$SRC/worker" "`$RPC/tf_pool" "`$RPC/tf_power"; do
    "`$BIN/hexagon-clang++" "`${DSP[@]}" -std=c++17 -mhvx -mhvx-length=128B -fno-exceptions -fno-rtti \
        -c "`$unit.cpp" -o "`$OUT/`$(basename "`$unit").o"
done
"`$BIN/hexagon-clang++" -mv73 -G0 -fpic -shared -Wl,-Bsymbolic -Wl,-soname=libjitter_hvx_skel.so \
    "`$OUT/"{skel,worker,tf_pool,tf_power}.o -nodefaultlibs -Wl,-Bstatic -lc++ -lc++abi -lc_eh -lgcc \
    -Wl,-Bdynamic -o "`$OUT/libjitter_hvx_skel.so"
ls -lh "`$OUT/libjitter_hvx_skel.so"
"@
$shPath = Join-Path $out 'build_dsp.sh'
[System.IO.File]::WriteAllText($shPath, ($sh -replace "`r`n", "`n") + "`n", [System.Text.UTF8Encoding]::new($false))
& wsl -d Ubuntu-24.04 -- bash "$wslOut/build_dsp.sh"
if ($LASTEXITCODE -ne 0) { throw "Hexagon v73 skel build failed (exit $LASTEXITCODE)" }

# 2. Build Android ARM64 host benchmarker + stub via Windows NDK 28.2
$hexSdk = Join-Path $ws 'staging\hexagon_sdk\6.4.0.2\Hexagon_SDK\6.4.0.2'
$ndkBin = Join-Path $AndroidSdk "ndk\$Ndk\toolchains\llvm\prebuilt\windows-x86_64\bin"
$clang   = Join-Path $ndkBin 'clang.exe'
$clangxx = Join-Path $ndkBin 'clang++.exe'
$incs = @(
    '-I', $out, '-I', $PSScriptRoot,
    '-I', (Join-Path $hexSdk 'incs'),
    '-I', (Join-Path $hexSdk 'incs\stddef'),
    '-I', (Join-Path $hexSdk 'ipc\fastrpc\rpcmem\inc')
)
& $clang --target=aarch64-linux-android33 -O2 -fPIE @incs -c -o (Join-Path $out 'stub.o') (Join-Path $out 'jitter_hvx_stub.c')
if ($LASTEXITCODE -ne 0) { throw "stub build failed" }
& $clangxx --target=aarch64-linux-android33 -std=c++17 -O3 -fPIE -pie -static-libstdc++ -Wall -Wno-unused-function `
    @incs -o (Join-Path $out 'jitter_hvx_bench') (Join-Path $PSScriptRoot 'jitter_hvx_bench.cpp') (Join-Path $out 'stub.o') `
    -L (Join-Path $hexSdk 'ipc\fastrpc\remote\ship\android_aarch64') -lcdsprpc -lm
if ($LASTEXITCODE -ne 0) { throw "jitter_hvx_bench build failed" }
Write-Output "Built $(Join-Path $out 'libjitter_hvx_skel.so') ($((Get-Item (Join-Path $out 'libjitter_hvx_skel.so')).Length) B)"
Write-Output "Built $(Join-Path $out 'jitter_hvx_bench') ($((Get-Item (Join-Path $out 'jitter_hvx_bench')).Length) B)"
