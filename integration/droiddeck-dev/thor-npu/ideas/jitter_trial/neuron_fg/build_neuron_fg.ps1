#Requires -Version 7.0
<#
.SYNOPSIS
    Build ZeroFG Neuron+ 720p & 1080p Hexagon v73 DSP skeletons, matching owner720/owner1080,
    the neuron_npud SOCK_SEQPACKET session launcher, inline client libzfn.a, and neuron_fg_bench.
    Outputs to staging\jitter_trial\neuron_fg.
#>
param(
    [string]$Ndk = '28.2.13676358',
    [string]$OutputRoot = ''
)
$ErrorActionPreference = 'Stop'
$ws = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $PSScriptRoot))))
. (Join-Path $ws 'scripts\android_build_toolchain.ps1')
$AndroidSdk = Resolve-AndroidSdk -AndroidSdk ''
$ndkBin = Join-Path $AndroidSdk "ndk\$Ndk\toolchains\llvm\prebuilt\windows-x86_64\bin"
$clang   = Join-Path $ndkBin 'aarch64-linux-android33-clang.cmd'
$clangpp = Join-Path $ndkBin 'aarch64-linux-android33-clang++.cmd'
$ar      = Join-Path $ndkBin 'llvm-ar.exe'

$resDir  = Join-Path $ws 'tools\thor-npu\zerofg\bench\resident'
$linkDir = Join-Path $resDir 'present\link'
$nfgDir  = $PSScriptRoot
$npuSr   = Join-Path $ws 'tools\thor-npu\ideas\jitter_trial\npu_sr'
$sdkDir  = Join-Path $ws 'staging\hexagon_sdk\6.4.0.2\Hexagon_SDK\6.4.0.2'
if (!$OutputRoot) { $OutputRoot = Join-Path $ws 'staging\jitter_trial' }
$out = [IO.Path]::GetFullPath((Join-Path $OutputRoot 'neuron_fg'))
New-Item -ItemType Directory -Force -Path "$out\720", "$out\1080" | Out-Null

# 1. Build 720p and 1080p Hexagon v73 DSP skeletons + qaic stubs in WSL Ubuntu-24.04
$wslWs  = '/mnt/' + $ws.Substring(0, 1).ToLower() + $ws.Substring(2).Replace('\', '/')
$wslSrc = "$wslWs/tools/thor-npu/zerofg/bench/resident"
$wslRpc = "$wslWs/tools/thor-npu/flow/rpc"
$wslOut = '/mnt/' + $out.Substring(0, 1).ToLower() + $out.Substring(2).Replace('\', '/')
$wslSdk = "$wslWs/staging/hexagon_sdk/6.4.0.2/Hexagon_SDK/6.4.0.2"

$sh = @"
set -euo pipefail
SDK="$wslSdk"
SRC="$wslSrc"
RPC="$wslRpc"
OUT="$wslOut"
TOOLS=("`$SDK"/tools/HEXAGON_Tools/*/Tools)
BIN="`${TOOLS[0]}/bin"
QURT="`$SDK/rtos/qurt/computev73/include"

for H in 720 1080; do
    D="`$OUT/`$H"
    mkdir -p "`$D"
    INC=(-I"`$SDK/incs" -I"`$SDK/incs/stddef" -I"`$D")
    "`$SDK/ipc/fastrpc/qaic/Ubuntu/qaic" -mdll "`${INC[@]}" -o "`$D" "`$SRC/resident.idl"
    INC+=("-DRESIDENT_HEIGHT=`$H")
    DSP=(-mv73 -G0 -fpic -O3 -D__V_DYNAMIC__ -I"`$QURT/qurt" -I"`$QURT/posix" "`${INC[@]}" -I"`$RPC")
    "`$BIN/hexagon-clang" "`${DSP[@]}" -c "`$D/resident_skel.c" -o "`$D/skel.o"
    for UNIT in "`$SRC/worker" "`$RPC/tf_pool" "`$RPC/tf_power"; do
        "`$BIN/hexagon-clang++" "`${DSP[@]}" -std=c++17 -mhvx -mhvx-length=128B -fno-exceptions -fno-rtti \
            -c "`$UNIT.cpp" -o "`$D/`$(basename "`$UNIT").o"
    done
    "`$BIN/hexagon-clang++" -mv73 -G0 -fpic -shared -Wl,-Bsymbolic -Wl,-soname=libresident_skel.so \
        "`$D/"{skel,worker,tf_pool,tf_power}.o -nodefaultlibs -Wl,-Bstatic -lc++ -lc++abi -lc_eh -lgcc \
        -Wl,-Bdynamic -o "`$D/libresident_skel.so"
    ls -lh "`$D/libresident_skel.so"
done
"@ -replace "`r`n", "`n"
$shFile = Join-Path $out 'build_dsp.sh'
[System.IO.File]::WriteAllText($shFile, $sh, (New-Object System.Text.UTF8Encoding($false)))
wsl -d Ubuntu-24.04 -- bash "$wslOut/build_dsp.sh"
if ($LASTEXITCODE -ne 0) { throw "Hexagon DSP build failed" }

# 2. Build unmodified Astra owner720 and owner1080 with Windows NDK 28.2
$sdkInc1 = Join-Path $sdkDir 'incs'
$sdkInc2 = Join-Path $sdkDir 'incs\stddef'
$rpcInc  = Join-Path $sdkDir 'ipc\fastrpc\rpcmem\inc'
$rpcLib  = Join-Path $sdkDir 'ipc\fastrpc\remote\ship\android_aarch64'

foreach ($H in @(720, 1080)) {
    $d = Join-Path $out "$H"
    # The generated FastRPC stub uses __FILE__ in error messages. Keep
    # the height and filename without embedding a user's build directory.
    & $clang -O2 -fPIE "-DRESIDENT_HEIGHT=$H" -I $sdkInc1 -I $sdkInc2 -I $d -I $rpcInc `
        "-fmacro-prefix-map=$d=neuron_fg/$H" `
        -c (Join-Path $d 'resident_stub.c') -o (Join-Path $d 'stub.o')
    if ($LASTEXITCODE -ne 0) { throw "stub$H failed" }
    & $clangpp -std=c++20 -O2 -fPIE "-DRESIDENT_HEIGHT=$H" -I $sdkInc1 -I $sdkInc2 -I $d -I $rpcInc `
        (Join-Path $linkDir 'owner.cpp') (Join-Path $nfgDir 'owner_stack_init.cpp') (Join-Path $d 'stub.o') `
        -pie -static-libstdc++ -landroid -llog `
        "-L$rpcLib" -lcdsprpc -o (Join-Path $out "owner$H")
    if ($LASTEXITCODE -ne 0) { throw "owner$H failed" }
}

# 3. Build inline client archive libzfn.a (zero FastRPC / Qualcomm deps, hidden visibility for .so parity!)
& $clangpp -std=c++20 -O3 -fPIC -fvisibility=hidden -fvisibility-inlines-hidden -DRESIDENT_HOST_ONLY -Wall -Wextra -Werror `
    -I (Join-Path $resDir '..') -c (Join-Path $linkDir 'inline.cpp') -o (Join-Path $out 'inline.o')
if ($LASTEXITCODE -ne 0) { throw "inline.cpp failed" }
& $ar rcsD (Join-Path $out 'libzfn.a') (Join-Path $out 'inline.o')
if ($LASTEXITCODE -ne 0) { throw "libzfn.a failed" }

# 4. Build neuron_npud launcher + neuron_fg_bench verifier
& $clangpp -std=c++20 -O2 -fPIE (Join-Path $nfgDir 'neuron_npud.cpp') -pie -static-libstdc++ -llog `
    -o (Join-Path $out 'neuron_npud')
if ($LASTEXITCODE -ne 0) { throw "neuron_npud failed" }

& $clangpp -std=c++20 -O2 -fPIE -I $linkDir -I $npuSr (Join-Path $nfgDir 'neuron_fg_bench.cpp') `
    (Join-Path $out 'libzfn.a') -pie -static-libstdc++ -landroid -llog `
    -o (Join-Path $out 'neuron_fg_bench')
if ($LASTEXITCODE -ne 0) { throw "neuron_fg_bench failed" }

& "$nfgDir\..\suite\build_probe.ps1" -OutputRoot $OutputRoot -Ndk $Ndk

foreach ($f in @('720\libresident_skel.so', '1080\libresident_skel.so', 'owner720', 'owner1080', 'libzfn.a', 'neuron_npud', 'neuron_fg_bench')) {
    $p = Join-Path $out $f
    Write-Host ("Built {0} ({1} B)" -f $f, (Get-Item $p).Length)
}
