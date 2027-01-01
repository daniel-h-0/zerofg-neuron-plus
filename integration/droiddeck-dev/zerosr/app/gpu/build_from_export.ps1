#Requires -Version 7.0
<#
Build the app's GPU check from an existing build_overlay export.
The DD and ZeroFG trees in NativeRoot are read-only inputs. If necessary,
apply the reviewed ZeroFG patch to a copy under the fresh output.
#>
param(
    [Parameter(Mandatory)][string]$NativeRoot,
    [Parameter(Mandatory)][string]$OutputRoot,
    [string]$Sdk = $env:ANDROID_HOME
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath $NativeRoot).Path
$out = [IO.Path]::GetFullPath($OutputRoot, $PWD.Path)
if (Test-Path -LiteralPath $out) { throw 'Use a fresh GPU build directory' }
foreach ($sub in 'dd','zfg','build') {
    $prefix = [IO.Path]::Combine($root, $sub) + [IO.Path]::DirectorySeparatorChar
    if ($out.StartsWith($prefix, [StringComparison]::OrdinalIgnoreCase)) { throw 'Keep GPU output separate from native inputs' }
}
function Get-GpuProbeHash([string]$Path) {
    return (Get-FileHash -Algorithm SHA256 -LiteralPath $Path).Hash.ToLowerInvariant()
}
$spec = Get-Content -LiteralPath "$root/build.json" -Raw | ConvertFrom-Json
if ($spec.droiddeck -cnotmatch '^[a-f0-9]{40}$' -or $spec.ndk -cnotmatch '^\d+\.\d+\.\d+$') {
    throw 'Invalid native build identity'
}
$pin = Get-Content -LiteralPath "$PSScriptRoot/zerofg.json" -Raw | ConvertFrom-Json
if ($spec.zerofg -isnot [string] -or $spec.zerofg -cne $pin.revision) {
    throw 'Unreviewed ZeroFG revision. Check its camera/cleanup dependency before changing the pin.'
}
if ($spec.compositor -isnot [string] -or (Get-GpuProbeHash "$root/libdroiddeckwayland.so") -cne $spec.compositor) {
    throw 'Native compositor and receipt disagree'
}
if ($spec.directRgba8 -isnot [string] -or $spec.directRgba8 -cne $pin.directRgba8) {
    throw 'Compositor was not built with direct RGBA8 support from the current ZeroFG pin'
}
$src = "$root/dd/app/src/main/cpp/waylandcomp/src"
# Keep the mandatory legacy set. Newer exports record additional headers
# beside it, including the motion shaders. Only read direct .h basenames
# here. The same receipt can name patches and pair-test files elsewhere.
$headers = @('grid_weights.h','grid_first_frag.h','grid_hidden_frag.h','grid_head15_comp.h','grid_head20_comp.h',
             'grid_continuous.h','grid_continuous_comp.h',
             'jitter_sr_hook.h','jitter_npu_grid.h','zero_timeline.h','jitter_spatial_frag.h','jitter_sequence.h','jitter_verify.h','jitter_shm.h',
             'jitter_rolling_frag.h','jsr_motion.h','jitter_cam_frag.h','jitter_detail_frag.h',
             'jitter_motion_frag.h','jitter_sr_frag.h','jitter_scene_frag.h','zero_transport.h')
foreach ($record in $spec.overlay.PSObject.Properties) {
    if ($record.Name -cmatch '\A[A-Za-z0-9_][A-Za-z0-9_.-]*\.h\z' -and $record.Name -cnotin $headers) {
        $headers += $record.Name
    }
}
foreach ($name in $headers) {
    if ($spec.overlay.$name -isnot [string] -or !(Test-Path -LiteralPath "$src/$name" -PathType Leaf) -or
        (Get-GpuProbeHash "$src/$name") -cne $spec.overlay.$name) {
        throw "Native overlay and receipt disagree on $name"
    }
}
$fg = "$root/zfg"
$dispatch = $spec.PSObject.Properties.Name -ccontains 'gpuDispatch'
$fastDrop = $spec.PSObject.Properties.Name -ccontains 'gpuFastDrop'
$pacedGroups = $spec.PSObject.Properties.Name -ccontains 'gpuPacedGroups'
if ($fastDrop -or $pacedGroups) {
    $python = (Get-Command python3 -CommandType Application -TotalCount 1).Source
    & $python -X utf8 "$PSScriptRoot/fast_drop.py" --verify-native $root
    if ($LASTEXITCODE) { throw 'Unexpected GPU planner export' }
}
if ($dispatch) {
    $python = (Get-Command python3 -CommandType Application -TotalCount 1).Source
    & $python -X utf8 "$PSScriptRoot/export_zerofg.py" --verify-dispatch "$root/build.json" $fg --linked "$root/libdroiddeckwayland.so"
    if ($LASTEXITCODE) { throw 'Unexpected compositor dispatch export' }
}
$file = 'src/df/df_context.cc'
$rc7 = 'src/rc7/rc7_context.cc'
$base = $pin.unpatched
$fixed = $pin.denseFlow
$hash = Get-GpuProbeHash "$fg/$file"
$isPatched = $hash -ceq $fixed
if (!$isPatched -and $hash -cne $base) { throw 'Unrecognized dense flow source' }
$inputs = @($pin.inputs.PSObject.Properties) + @($pin.baseSources.PSObject.Properties) + @($pin.baseShaders.PSObject.Properties)
foreach ($change in $pin.patchedFiles.PSObject.Properties) {
    if ($change.Name -cnotin $inputs.Name -or $change.Name -cin 'CMakeLists.txt','shaders/prebuilt/rc3/df_cut.h') {
        throw "Unexpected ZeroFG patch target $($change.Name)"
    }
}
foreach ($inputFile in $inputs) {
    # The optional manifest verified the whole tree including these two overrides.
    if ($dispatch -and $inputFile.Name -cin 'CMakeLists.txt','src/zerofg.cc') { continue }
    $change = $pin.patchedFiles.PSObject.Properties[$inputFile.Name]
    $expected = if ($isPatched -and $inputFile.Name -ceq 'CMakeLists.txt') { $pin.cmake }
                elseif ($isPatched -and $inputFile.Name -ceq 'shaders/prebuilt/rc3/df_cut.h') { $pin.sceneCut }
                elseif ($isPatched -and $change) { $change.Value }
                else { $inputFile.Value }
    if ((Get-GpuProbeHash "$fg/$($inputFile.Name)") -cne $expected) {
        throw "Unexpected ZeroFG input $($inputFile.Name)"
    }
}
$patch = "$PSScriptRoot/zerofg-1e4b887c-clean-sync.patch"
$patchId = Get-GpuProbeHash $patch
if ($patchId -cne $pin.zeroFgPatch) {
    throw 'Pinned ZeroFG patch changed'
}
$expectedRc7 = if ($isPatched) { $pin.rc7 } else { $pin.rc7Unpatched }
if ((Get-GpuProbeHash "$fg/$rc7") -cne $expectedRc7) {
    throw 'RC7 source does not match the dense flow export'
}
if ($isPatched -and ($spec.denseFlow -isnot [string] -or $spec.denseFlow -cne $fixed -or
                          $spec.zeroFgPatch -isnot [string] -or $spec.zeroFgPatch -cne $patchId)) {
    throw 'Compositor receipt does not match the exported ZeroFG patch'
}
if (!$isPatched) {
    # An older diagnostic receipt may omit these fields. If it does make
    # a source claim, it must describe the actual unpatched export.
    if ($null -ne $spec.zeroFgPatch -or
        ($null -ne $spec.denseFlow -and ($spec.denseFlow -isnot [string] -or $spec.denseFlow -cne $base))) {
        throw 'Compositor receipt does not match the unpatched ZeroFG source'
    }
    $copy = "$out/source"
    New-Item -ItemType Directory -Path $copy | Out-Null
    foreach ($part in 'CMakeLists.txt','src','include','shaders','tools','LICENSE','LICENSE-GPL-2.0','ATTRIBUTION.md') {
        Copy-Item -LiteralPath "$fg/$part" -Destination $copy -Recurse
    }
    $opts = @('-c','core.autocrlf=false','-c','core.eol=lf','-C',$copy,'--git-dir=.git','--work-tree=.',
              'apply','--no-index')
    & git @opts --check $patch
    if ($LASTEXITCODE) { throw 'ZeroFG sync patch preflight failed' }
    & git @opts $patch
    if ($LASTEXITCODE -or (Get-GpuProbeHash "$copy/CMakeLists.txt") -cne $pin.cmake -or
        (Get-GpuProbeHash "$copy/$file") -cne $fixed -or
        (Get-GpuProbeHash "$copy/shaders/prebuilt/rc3/df_cut.h") -cne $pin.sceneCut -or
        (Get-GpuProbeHash "$copy/$rc7") -cne $pin.rc7) {
        throw 'ZeroFG sync patch did not match the expected output'
    }
    $fg = $copy
    foreach ($change in $pin.patchedFiles.PSObject.Properties) {
        if ((Get-GpuProbeHash "$fg/$($change.Name)") -cne $change.Value) {
            throw "ZeroFG sync patch disagrees on $($change.Name)"
        }
    }
    Write-Warning 'Only the probe copy received the RC7 compatibility patch. Apply the same patch to the native build inputs before shipping.'
}
& "$PSScriptRoot/android.ps1" -DroidDeck "$root/dd" -ZeroFG $fg -OutputRoot $out -Sdk $Sdk -Ndk $spec.ndk
$binary = "$out/libzerogpucheck.so"
if ($dispatch) {
    & $python -X utf8 "$PSScriptRoot/export_zerofg.py" --verify-dispatch "$root/build.json" $fg --linked $binary
    if ($LASTEXITCODE) { throw 'Probe lost a ZeroFG dispatch path' }
}
$probeReceipt = [ordered]@{
    schema = 1
    droiddeck = $spec.droiddeck
    zerofg = $spec.zerofg
    directRgba8 = $pin.directRgba8
    ndk = $spec.ndk
    minApi = 28
    abi = 'arm64-v8a'
    compositor = $spec.compositor
    runtime = $spec.runtime
    denseFlow = $fixed
    zeroFgPatch = $patchId
    compositorHasSyncFix = $isPatched
    probe = Get-GpuProbeHash $binary
    bytes = (Get-Item -LiteralPath $binary).Length
}
if ($dispatch) { $probeReceipt.gpuDispatch = $spec.gpuDispatch }
if ($fastDrop) { $probeReceipt.gpuFastDrop = $spec.gpuFastDrop }
if ($pacedGroups) { $probeReceipt.gpuPacedGroups = $spec.gpuPacedGroups }
$probeReceipt | ConvertTo-Json | Set-Content -LiteralPath "$out/probe.json"
Get-FileHash -LiteralPath $binary
