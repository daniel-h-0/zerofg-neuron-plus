#Requires -Version 7.0
<#
.SYNOPSIS
    Manage the opt-in Hexagon v73 ZeroFG Neuron+ session daemon (neuron_npud + owner720/owner1080)
    on the AYN Thor for DroidDeck's live NPU Frame Generation lane.
    Never starts or stops the cDSP (requires Thor NPU Kit's cDSP already running).
.EXAMPLE
    .\tools\thor-npu\ideas\jitter_trial\neuron_fg\thor_neuron_npud.ps1 -Action start
    .\tools\thor-npu\ideas\jitter_trial\neuron_fg\thor_neuron_npud.ps1 -Action status
    .\tools\thor-npu\ideas\jitter_trial\neuron_fg\thor_neuron_npud.ps1 -Action stop
#>
param(
    [Parameter(Mandatory)][ValidateSet('start', 'stop', 'status')]
    [string]$Action,
    [string]$Endpoint = ''
)
$ErrorActionPreference = 'Stop'
$ws = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $PSScriptRoot))))
$cfg = Get-Content -LiteralPath (Join-Path $ws 'config\thor.json') -Raw | ConvertFrom-Json
$adb = Join-Path $ws $cfg.paths.adb
if (-not $Endpoint) { $Endpoint = $cfg.device.adb_serial }

$nfgOut = Join-Path $ws 'staging\jitter_trial\neuron_fg'

& $adb disconnect $Endpoint 2>&1 | Out-Null
& $adb connect $Endpoint | Out-Null
try {
    if ($Action -eq 'status') {
        @'
echo "cdsp=$(cat /sys/class/remoteproc/remoteproc3/state 2>/dev/null || echo NA) printk_delay=$(cat /proc/sys/kernel/printk_delay 2>/dev/null || echo NA)"
ps -ef | grep -E 'neuron_npud|owner720|owner1080' | grep -v grep || echo "neuron_npud: stopped"
tail -n 10 /data/local/tmp/thor_neuron_npud/daemon.log 2>/dev/null || true
'@ | & $adb -s $Endpoint shell "su"
        return
    }
    if ($Action -eq 'stop') {
        @'
pkill -TERM -x neuron_npud 2>/dev/null || true
pkill -TERM -x owner720 2>/dev/null || true
pkill -TERM -x owner1080 2>/dev/null || true
sleep 1
rm -rf /data/local/tmp/thor_neuron_npud
echo "neuron_npud stopped and cleaned"
'@ | & $adb -s $Endpoint shell "su"
        return
    }
    foreach ($req in @('neuron_npud', 'owner720', 'owner1080', '720\libresident_skel.so', '1080\libresident_skel.so')) {
        if (-not (Test-Path -LiteralPath (Join-Path $nfgOut $req))) {
            throw "Missing $req; run .\tools\thor-npu\ideas\jitter_trial\neuron_fg\build_neuron_fg.ps1 first"
        }
    }
    & $adb -s $Endpoint shell "su -c 'pkill -TERM -x neuron_npud 2>/dev/null || true; pkill -TERM -x owner720 2>/dev/null || true; pkill -TERM -x owner1080 2>/dev/null || true'; rm -rf /data/local/tmp/thor_neuron_npud && mkdir -p /data/local/tmp/thor_neuron_npud/720 /data/local/tmp/thor_neuron_npud/1080"
    & $adb -s $Endpoint push "$nfgOut\neuron_npud" /data/local/tmp/thor_neuron_npud/neuron_npud | Out-Null
    & $adb -s $Endpoint push "$nfgOut\owner720" /data/local/tmp/thor_neuron_npud/owner720 | Out-Null
    & $adb -s $Endpoint push "$nfgOut\owner1080" /data/local/tmp/thor_neuron_npud/owner1080 | Out-Null
    & $adb -s $Endpoint push "$nfgOut\720\libresident_skel.so" /data/local/tmp/thor_neuron_npud/720/libresident_skel.so | Out-Null
    & $adb -s $Endpoint push "$nfgOut\1080\libresident_skel.so" /data/local/tmp/thor_neuron_npud/1080/libresident_skel.so | Out-Null
    @'
set -e
if [ "$(cat /sys/class/remoteproc/remoteproc3/state 2>/dev/null)" != "running" ]; then
    echo "ERROR: cDSP is not running (start via Thor NPU Kit first)"
    exit 1
fi
D=/data/local/tmp/thor_neuron_npud
chmod 755 "$D/neuron_npud" "$D/owner720" "$D/owner1080"
nohup "$D/neuron_npud" --dir "$D" > "$D/daemon.log" 2>&1 < /dev/null &
sleep 1
ps -ef | grep neuron_npud | grep -v grep
cat "$D/daemon.log"
'@ | & $adb -s $Endpoint shell "su"
} finally {
    & $adb disconnect $Endpoint 2>&1 | Out-Null
}
