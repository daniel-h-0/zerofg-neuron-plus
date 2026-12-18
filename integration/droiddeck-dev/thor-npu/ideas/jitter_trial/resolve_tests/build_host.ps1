#Requires -Version 7.0
# Build the offscreen comparison with MSVC, Android's Vulkan headers and the system loader.
param(
    [Parameter(Mandatory)][string]$Output,
    [string]$VcVars
)
$ErrorActionPreference = 'Stop'
$workspace = (Resolve-Path "$PSScriptRoot/../../../../..").Path
. "$workspace/scripts/android_build_toolchain.ps1"
$sdk = Resolve-AndroidSdk -AndroidSdk ''
$version = (Get-Content -LiteralPath "$workspace/config/thor_droiddeck_npu.json" -Raw | ConvertFrom-Json).build.ndk
$include = "$sdk/ndk/$version/toolchains/llvm/prebuilt/windows-x86_64/sysroot/usr/include"
if (-not $VcVars) {
    $vswhere = Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Microsoft Visual Studio/Installer/vswhere.exe'
    if (-not (Test-Path -LiteralPath $vswhere)) { throw 'Provide -VcVars pointing to vcvars64.bat' }
    $vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vs) { throw 'MSVC not found. Provide -VcVars pointing to vcvars64.bat' }
    $VcVars = Join-Path $vs 'VC/Auxiliary/Build/vcvars64.bat'
}
$vc = (Resolve-Path -LiteralPath $VcVars).Path
New-Item -ItemType Directory -Force -Path "$Output/obj" | Out-Null
$obj = (Resolve-Path "$Output/obj").Path
foreach ($folder in 'vulkan', 'vk_video') {
    New-Item -ItemType Directory -Force -Path "$obj/$folder" | Out-Null
    Copy-Item -Path "$include/$folder/*.h" -Destination "$obj/$folder" -Force
}
# Generate a small import library without requiring a separate Vulkan SDK install.
$source = "$PSScriptRoot/replay.cpp"
$symbols = [regex]::Matches([IO.File]::ReadAllText($source), '\bvk[A-Z][A-Za-z0-9]+(?=\()') |
    ForEach-Object Value | Sort-Object -Unique
$exports = @('LIBRARY vulkan-1.dll', 'EXPORTS') + $symbols
[IO.File]::WriteAllLines("$obj/vulkan.def", [string[]]$exports, [Text.Encoding]::ASCII)
$commands = @"
@echo off
setlocal
call "%~1" >nul
if errorlevel 1 exit /b 1
cd /d "%~dp0"
if errorlevel 1 exit /b 1
lib /NOLOGO /MACHINE:X64 /DEF:vulkan.def /OUT:vulkan-1.lib
if errorlevel 1 exit /b 1
cl /nologo /O2 /W4 /WX /EHsc /std:c++17 /MT /I. "%~2" vulkan-1.lib /Fe:"..\replay.exe"
"@
Set-Content -LiteralPath "$obj/build.cmd" -Value $commands -Encoding ascii
& "$obj/build.cmd" $vc $source
if ($LASTEXITCODE) { throw 'Failed to build replay.exe' }
