#Requires -Version 7.0
param(
    [Parameter(Mandatory)][string]$DroidDeck,
    [Parameter(Mandatory)][string]$ZeroFG,
    [Parameter(Mandatory)][string]$OutputRoot,
    [string]$Ndk = '28.2.13676358',
    [string]$Sdk = $env:ANDROID_HOME,
    [switch]$BuildHooks
)
$ErrorActionPreference = 'Stop'
if (-not $Sdk) { $Sdk = $env:ANDROID_SDK_ROOT }
if (-not $Sdk) { throw 'Specify -Sdk or set ANDROID_HOME' }
$nd = "$Sdk/ndk/$Ndk"
. "$PSScriptRoot/ndk_host.ps1"
$tools = Get-ZeroNdkHost $nd
$bin = $tools.Bin
$root = [IO.Path]::GetFullPath($OutputRoot, $PWD.Path)
$dd = (Resolve-Path -LiteralPath $DroidDeck).Path
$fg = (Resolve-Path -LiteralPath $ZeroFG).Path
New-Item -ItemType Directory -Force -Path "$root/tmp" | Out-Null
$oldTemp = $env:TEMP
$oldTmp = $env:TMP
try {
    $env:TEMP = "$root/tmp"
    $env:TMP = "$root/tmp"
    & cmake -G $tools.Generator -S $PSScriptRoot -B "$root/build" "-DCMAKE_MAKE_PROGRAM=$($tools.Make)" `
        "-DCMAKE_TOOLCHAIN_FILE=$nd/build/cmake/android.toolchain.cmake" -DANDROID_PLATFORM=android-28 -DANDROID_ABI=arm64-v8a `
        -DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON -DANDROID_STL=c++_static -DCMAKE_BUILD_TYPE=Release "-DDD_DIR=$dd" "-DFG_DIR=$fg"
    if ($LASTEXITCODE) { throw 'configure failed' }
    $targets = @('zerogpucheck')
    $products = @('libzerogpucheck.so')
    if ($BuildHooks) {
        $targets += 'main_hook'
        $products += @('adrenotools/src/hook/libhook_impl.so', 'adrenotools/src/hook/libmain_hook.so')
    }
    $jobs = if ($env:THOR_JOBS -match '^[1-9][0-9]*$') { [int]$env:THOR_JOBS } else { 5 }
    & cmake --build "$root/build" --parallel $jobs --target @targets
    if ($LASTEXITCODE) { throw 'build failed' }
    foreach ($item in $products) {
        $lib = Join-Path $root ([IO.Path]::GetFileName($item))
        & "$bin/llvm-strip$($tools.Exe)" --strip-unneeded "$root/build/$item" -o $lib
        if ($LASTEXITCODE) { throw 'strip failed' }
        $elf = & "$bin/llvm-readelf$($tools.Exe)" -W -l -d $lib
        if ($LASTEXITCODE) { throw 'ELF report failed' }
        $elf | Set-Content "$lib.elf"
        $segments = @($elf | Where-Object { $_ -match '^\s+LOAD\s+' })
        if ($segments.Count -lt 2 -or ($segments | Where-Object { $_ -notmatch '0x4000\s*$' })) {
            throw "Expected 16 KiB load segments on $item"
        }
        $meta = Get-Item -LiteralPath $lib
        "$($meta.Name) bytes=$($meta.Length) sha256=$((Get-FileHash $lib).Hash)"
    }
} finally {
    $env:TEMP = $oldTemp
    $env:TMP = $oldTmp
}
