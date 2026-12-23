#Requires -Version 7.0
<#
.SYNOPSIS
    Deploy, toggle, inspect, or roll back the Thor Hybrid Jitter-SR + Astra ZeroSR Grid15/20
    stack (Bionic VK_LAYER_THOR_jitter_trial with auto-skip + hybrid libdroiddeckwayland.so)
    for DroidDeck 0.8.0085 (main at c83d4bc).
.EXAMPLE
    .\tools\thor-npu\ideas\jitter_trial\thor_jitter_deploy.ps1 -Action install -Global -GridMode full
    .\tools\thor-npu\ideas\jitter_trial\thor_jitter_deploy.ps1 -Action enable -CompositorMode 1 -GridMode lite
    .\tools\thor-npu\ideas\jitter_trial\thor_jitter_deploy.ps1 -Action status
    .\tools\thor-npu\ideas\jitter_trial\thor_jitter_deploy.ps1 -Action rollback
#>
param(
    [Parameter(Mandatory)][ValidateSet('install', 'enable', 'disable', 'rollback', 'status')]
    [string]$Action,
    [switch]$Global,
    [string[]]$AppIds = @(),
    [ValidateSet('1', '2', '3', '0')]
    [string]$CompositorMode = '1',
    [ValidateSet('lite', 'full', 'npu', 'off')]
    [string]$GridMode = 'lite',
    [ValidateSet('ui', 'off', 'gpu', 'neuron')]
    [string]$FgMode = 'ui',
    [ValidateSet(0, 2, 3, 4)]
    [int]$FgMult = 0,
    [ValidateRange(52, 70)]
    [int]$NeuronMode = 70,
    [ValidateRange(1, 3)]
    [int]$NeuronCorner = 1,
    [switch]$NpuSync,
    [switch]$NoTaaSkip,
    [string]$Endpoint = ''
)
$ErrorActionPreference = 'Stop'
$ws = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $PSScriptRoot)))
$cfg = Get-Content -LiteralPath (Join-Path $ws 'config\thor.json') -Raw | ConvertFrom-Json
$adb = Join-Path $ws $cfg.paths.adb
if (-not $Endpoint) { $Endpoint = $cfg.device.adb_serial }

$layerDir = Join-Path $ws 'staging\jitter_trial\build_out\out\jitter-trial-android-bionic-aarch64'
$compLib  = Join-Path $ws 'staging\jitter_trial\compositor\libdroiddeckwayland-c83d4bc-jitter-sr.so'
$bakDir   = Join-Path $ws 'recovery\thor_jitter_trial\20261216-pre-jitter'

function Invoke-Thor([string]$Script) {
    $Script | & $adb -s $Endpoint shell "su"
    if ($LASTEXITCODE -ne 0) { throw "Remote command failed (exit $LASTEXITCODE)" }
}

& $adb connect $Endpoint | Out-Null
try {
    if ($Action -eq 'status') {
        Invoke-Thor @'
PKG=/data/user/0/com.droiddeck.launcher
APK=$(pm path com.droiddeck.launcher | sed 's/^package://')
D=$(dirname "$APK")/lib/arm64
echo "libdroiddeckwayland.so: $(sha256sum "$D/libdroiddeckwayland.so" | cut -c1-16) (stock APK: $(unzip -p "$APK" lib/arm64-v8a/libdroiddeckwayland.so | sha256sum | cut -c1-16))"
echo "game-environment.json:  $(sha256sum $PKG/files/game-environment.json | cut -c1-16)"
ls -la $PKG/files/jitter-trial/ 2>/dev/null || echo "files/jitter-trial: absent"
echo "--- jitter-trial.conf ---"
cat $PKG/files/jitter-trial/jitter-trial.conf 2>/dev/null || true
echo "--- compositor.conf ---"
cat $PKG/files/jitter-trial/compositor.conf 2>/dev/null || true
echo "--- auto-skip.state ---"
cat $PKG/files/jitter-trial/auto-skip.state 2>/dev/null || echo "(none)"
'@
        return
    }

    if ($Action -eq 'enable' -or $Action -eq 'disable') {
        $en = if ($Action -eq 'enable') { 1 } else { 0 }
        $lm = if ($Action -eq 'enable') { 'spirv' } else { 'off' }
        $ns = if ($NpuSync) { 1 } else { 0 }
        $ts = if ($NoTaaSkip) { 0 } else { 1 }
        Invoke-Thor @"
PKG=/data/user/0/com.droiddeck.launcher
DIR=`$PKG/files/jitter-trial
CTX=`$(ls -Zd `$DIR | awk '{print `$1}')
rm -f `$DIR/auto-skip.state
cat > `$DIR/jitter-trial.conf.new << 'EOF'
mode=$lm
arm=1
pattern=rgss4
dump=1
w_guard=1
flip_y=auto
auto_skip_upscale=1
auto_skip_scaled=1
EOF
cat > `$DIR/compositor.conf.new << 'EOF'
enable=$en
mode=$CompositorMode
grid=$GridMode
npu_sync=$ns
grid_strength=1.0
auto_skip_taa=$ts
phase_lag=0
sign=1
sharp=0.40
sigma_inv=7.0
static_thresh=0.008
motion_lo=0.012
motion_hi=0.032
cam_lo=0.22
cam_hi=0.38
dump_frames=0
fg=$FgMode
fg_force_mult=$FgMult
neuron_mode=$NeuronMode
neuron_corner=$NeuronCorner
EOF
chown 10271:10271 `$DIR/jitter-trial.conf.new `$DIR/compositor.conf.new
chmod 644 `$DIR/jitter-trial.conf.new `$DIR/compositor.conf.new
chcon -h `$CTX `$DIR/jitter-trial.conf.new `$DIR/compositor.conf.new
mv `$DIR/jitter-trial.conf.new `$DIR/jitter-trial.conf
mv `$DIR/compositor.conf.new `$DIR/compositor.conf
echo "Switched live: layer=$lm compositor_enable=$en mode=$CompositorMode grid=$GridMode fg=$FgMode mult=$FgMult neuron_mode=$NeuronMode"
"@
        return
    }

    if ($Action -eq 'rollback') {
        if (-not (Test-Path "$bakDir\game-environment.json")) { throw "Missing backup at $bakDir" }
        & $adb -s $Endpoint push "$bakDir\game-environment.json" /data/local/tmp/jt_bak_env.json | Out-Null
        Invoke-Thor @'
PKG=/data/user/0/com.droiddeck.launcher
APK=$(pm path com.droiddeck.launcher | sed 's/^package://')
D=$(dirname "$APK")/lib/arm64
LIB=libdroiddeckwayland.so
cmd activity stop-app --user 0 com.droiddeck.launcher
sleep 2
O=$(stat -c %u:%g "$D/$LIB"); M=$(stat -c %a "$D/$LIB"); C=$(ls -Z "$D/$LIB" | awk '{print $1}')
unzip -p "$APK" lib/arm64-v8a/$LIB > "$D/$LIB.stock"
chown $O "$D/$LIB.stock" && chmod $M "$D/$LIB.stock" && chcon -h $C "$D/$LIB.stock"
mv "$D/$LIB.stock" "$D/$LIB"
ECTX=$(ls -Zd $PKG/files/game-environment.json | awk '{print $1}')
cp /data/local/tmp/jt_bak_env.json $PKG/files/game-environment.json.stock
chown 10271:10271 $PKG/files/game-environment.json.stock
chmod 600 $PKG/files/game-environment.json.stock
chcon -h $ECTX $PKG/files/game-environment.json.stock
mv $PKG/files/game-environment.json.stock $PKG/files/game-environment.json
rm -rf /data/local/tmp/jt_bak_env.json $PKG/files/jitter-trial
echo "Rolled back stock libdroiddeckwayland.so ($(sha256sum "$D/$LIB" | cut -c1-16)) and game-environment.json ($(sha256sum $PKG/files/game-environment.json | cut -c1-16))"
'@
        return
    }

    if ($Action -eq 'install') {
        if (-not (Test-Path "$layerDir\libVkLayer_thor_jitter_trial.so")) { throw "Build layer first: .\tools\thor-npu\ideas\jitter_trial\build.ps1" }
        if (-not (Test-Path $compLib)) { throw "Missing custom compositor library: $compLib" }
        $wantLibSha = (Get-FileHash $compLib -Algorithm SHA256).Hash.ToLower()
        $useGlobal = $Global -or ($AppIds.Count -eq 0)

        . (Join-Path $ws 'scripts\workspace_runtime.ps1')
        $python = Resolve-WorkspacePython
        $tmpEnv = Join-Path $ws 'staging\jitter_trial\game-environment.deploy.json'
        $idArg = ($AppIds -join ',')
        $globFlag = if ($useGlobal) { '1' } else { '0' }
        & $python -X utf8 -c @"
import json, pathlib
src = pathlib.Path(r'$bakDir\game-environment.json')
data = json.loads(src.read_text(encoding='utf-8'))
jdir = '/data/user/0/com.droiddeck.launcher/files/jitter-trial'
env = {
    'VK_ADD_LAYER_PATH': jdir,
    'VK_LOADER_LAYERS_ENABLE': 'VK_LAYER_THOR_jitter_trial',
    'JITTER_TRIAL_CONFIG': f'{jdir}/jitter-trial.conf',
    'JITTER_TRIAL_LOG': f'{jdir}/jitter-trial.log',
    'JITTER_TRIAL_SHM': f'{jdir}/jitter-state.bin',
    'JITTER_TRIAL_AUTOSKIP': f'{jdir}/auto-skip.state',
}
if '$globFlag' == '1':
    data.setdefault('shared', {}).update(env)
else:
    for aid in '$idArg'.split(','):
        aid = aid.strip()
        if aid:
            data.setdefault('games', {}).setdefault(aid, {}).update(env)
pathlib.Path(r'$tmpEnv').write_text(json.dumps(data, separators=(',', ':')), encoding='utf-8')
"@
        & $adb -s $Endpoint push "$layerDir\libVkLayer_thor_jitter_trial.so" /data/local/tmp/jt_layer.so | Out-Null
        & $adb -s $Endpoint push "$layerDir\VkLayer_thor_jitter_trial.json" /data/local/tmp/jt_layer.json | Out-Null
        & $adb -s $Endpoint push $compLib /data/local/tmp/jt_comp.so | Out-Null
        & $adb -s $Endpoint push $tmpEnv /data/local/tmp/jt_env.json | Out-Null

        $ns = if ($NpuSync) { 1 } else { 0 }
        $scopeDesc = if ($useGlobal) { 'GLOBAL (shared)' } else { "apps [$idArg]" }
        Invoke-Thor @"
PKG=/data/user/0/com.droiddeck.launcher
DIR=`$PKG/files/jitter-trial
APK=`$(pm path com.droiddeck.launcher | sed 's/^package://')
D=`$(dirname "`$APK")/lib/arm64
LIB=libdroiddeckwayland.so
cmd activity stop-app --user 0 com.droiddeck.launcher
sleep 2
O=`$(stat -c %u:%g "`$D/`$LIB"); M=`$(stat -c %a "`$D/`$LIB"); C=`$(ls -Z "`$D/`$LIB" | awk '{print `$1}')
cp /data/local/tmp/jt_comp.so "`$D/`$LIB.new"
chown `$O "`$D/`$LIB.new" && chmod `$M "`$D/`$LIB.new" && chcon -h `$C "`$D/`$LIB.new"
GOT=`$(sha256sum "`$D/`$LIB.new" | cut -c1-64)
[ "`$GOT" = "$wantLibSha" ] || { rm -f "`$D/`$LIB.new"; echo "SHA_MISMATCH"; exit 1; }
mv "`$D/`$LIB.new" "`$D/`$LIB"

CTX=`$(ls -Zd `$PKG/files | awk '{print `$1}')
mkdir -p `$DIR
rm -f `$DIR/jitter-trial.log `$DIR/jitter-state.bin `$DIR/auto-skip.state
cp /data/local/tmp/jt_layer.so `$DIR/libVkLayer_thor_jitter_trial.so
cp /data/local/tmp/jt_layer.json `$DIR/VkLayer_thor_jitter_trial.json
cat > `$DIR/jitter-trial.conf << 'EOF'
mode=spirv
arm=1
pattern=rgss4
dump=1
w_guard=1
flip_y=auto
auto_skip_upscale=1
auto_skip_scaled=1
EOF
cat > `$DIR/compositor.conf << 'EOF'
enable=1
mode=$CompositorMode
grid=$GridMode
npu_sync=$ns
grid_strength=1.0
auto_skip_taa=1
phase_lag=0
sign=1
sharp=0.40
sigma_inv=7.0
static_thresh=0.008
motion_lo=0.012
motion_hi=0.032
cam_lo=0.22
cam_hi=0.38
dump_frames=0
fg=$FgMode
fg_force_mult=$FgMult
neuron_mode=$NeuronMode
neuron_corner=$NeuronCorner
EOF
chown -R 10271:10271 `$DIR
chmod 755 `$DIR `$DIR/libVkLayer_thor_jitter_trial.so
chmod 644 `$DIR/VkLayer_thor_jitter_trial.json `$DIR/jitter-trial.conf `$DIR/compositor.conf
chcon -h `$CTX `$DIR `$DIR/libVkLayer_thor_jitter_trial.so `$DIR/VkLayer_thor_jitter_trial.json `$DIR/jitter-trial.conf `$DIR/compositor.conf

ECTX=`$(ls -Zd `$PKG/files/game-environment.json | awk '{print `$1}')
cp /data/local/tmp/jt_env.json `$PKG/files/game-environment.json.new
chown 10271:10271 `$PKG/files/game-environment.json.new
chmod 600 `$PKG/files/game-environment.json.new
chcon -h `$ECTX `$PKG/files/game-environment.json.new
mv `$PKG/files/game-environment.json.new `$PKG/files/game-environment.json
# Also keep guest mirror synchronized right away
GUEST=`$PKG/files/linuxfs/root/.config/droiddeck/game-environment.json
if [ -f "`$GUEST" ]; then
  GCTX=`$(ls -Zd "`$GUEST" | awk '{print `$1}')
  cp `$PKG/files/game-environment.json "`$GUEST.new"
  chown 10271:10271 "`$GUEST.new" && chmod 600 "`$GUEST.new" && chcon -h `$GCTX "`$GUEST.new"
  mv "`$GUEST.new" "`$GUEST"
fi
rm -f /data/local/tmp/jt_layer.so /data/local/tmp/jt_layer.json /data/local/tmp/jt_comp.so /data/local/tmp/jt_env.json
echo "Installed Hybrid Jitter-SR + Astra ZeroSR Grid ($GridMode) for $scopeDesc (sha=`$(echo `$GOT | cut -c1-12))"
"@
    }
} finally {
    & $adb disconnect $Endpoint | Out-Null
}
