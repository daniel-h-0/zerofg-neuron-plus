#Requires -Version 7.0
<#
.SYNOPSIS
    Manage the opt-in Hexagon v73 HTP ZeroSR15/ZeroSR20 spatial residual daemon (zsr_npud)
    on the AYN Thor for `grid=npu` mode in DroidDeck's Hybrid Jitter-SR compositor.
    Never starts or stops the cDSP (requires Thor NPU Kit's cDSP already running).
.EXAMPLE
    .\tools\thor-npu\ideas\jitter_trial\npu_sr\thor_zsr_npud.ps1 -Action start
    .\tools\thor-npu\ideas\jitter_trial\thor_jitter_deploy.ps1 -Action enable -GridMode npu
    .\tools\thor-npu\ideas\jitter_trial\npu_sr\thor_zsr_npud.ps1 -Action status
    .\tools\thor-npu\ideas\jitter_trial\npu_sr\thor_zsr_npud.ps1 -Action stop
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

$npuOut = Join-Path $ws 'staging\jitter_trial\npu_sr'
$qnnDir = Join-Path $ws 'staging\thor_npu\qnn'

& $adb disconnect $Endpoint 2>&1 | Out-Null
& $adb connect $Endpoint | Out-Null
try {
    if ($Action -eq 'status') {
        @'
echo "cdsp=$(cat /sys/class/remoteproc/remoteproc3/state 2>/dev/null || echo NA) printk_delay=$(cat /proc/sys/kernel/printk_delay 2>/dev/null || echo NA)"
ps -ef | grep zsr_npud | grep -v grep || echo "zsr_npud: stopped"
cat /data/local/tmp/thor_zsr_npud/daemon.log 2>/dev/null | grep -v "qnn\[2\]" | tail -n 10 || true
'@ | & $adb -s $Endpoint shell "su"
        return
    }
    if ($Action -eq 'stop') {
        @'
pkill -TERM -x zsr_npud 2>/dev/null || true
sleep 1
rm -rf /data/local/tmp/thor_zsr_npud
echo "zsr_npud stopped and cleaned"
'@ | & $adb -s $Endpoint shell "su"
        return
    }
    if (-not (Test-Path -LiteralPath (Join-Path $npuOut 'zsr_npud'))) {
        throw "zsr_npud not built; run .\tools\thor-npu\ideas\jitter_trial\npu_sr\build_npu_sr.ps1 first"
    }
    & $adb -s $Endpoint shell "su -c 'pkill -TERM -x zsr_npud 2>/dev/null || true'; rm -rf /data/local/tmp/thor_zsr_npud && mkdir -p /data/local/tmp/thor_zsr_npud/ctx /data/local/tmp/thor_zsr_npud/zerosr15 /data/local/tmp/thor_zsr_npud/zerosr20"
    & $adb -s $Endpoint push "$npuOut\zsr_npud" /data/local/tmp/thor_zsr_npud/zsr_npud | Out-Null
    & $adb -s $Endpoint push "$npuOut\libthor_npu_selftest.so" /data/local/tmp/thor_zsr_npud/libthor_npu_selftest.so | Out-Null
    foreach ($lib in @('libQnnHtp.so', 'libQnnHtpPrepare.so', 'libQnnHtpV73Stub.so', 'libQnnHtpV73Skel.so', 'libQnnSystem.so')) {
        & $adb -s $Endpoint push "$qnnDir\$lib" "/data/local/tmp/thor_zsr_npud/$lib" | Out-Null
    }
    foreach ($sub in @('zerosr15', 'zerosr20')) {
        & $adb -s $Endpoint push "$npuOut\$sub\plan.txt" "/data/local/tmp/thor_zsr_npud/$sub/plan.txt" | Out-Null
        & $adb -s $Endpoint push "$npuOut\$sub\quant.txt" "/data/local/tmp/thor_zsr_npud/$sub/quant.txt" | Out-Null
        $ctx = Join-Path $npuOut "ctx\${sub}_opt3.ctx"
        if (Test-Path -LiteralPath $ctx) {
            & $adb -s $Endpoint push $ctx "/data/local/tmp/thor_zsr_npud/ctx/${sub}_opt3.ctx" | Out-Null
        }
    }
    @'
set -e
if [ "$(cat /sys/class/remoteproc/remoteproc3/state 2>/dev/null)" != "running" ]; then
    echo "ERROR: cDSP is not running (start via Thor NPU Kit first)"
    exit 1
fi
D=/data/local/tmp/thor_zsr_npud
chmod 755 "$D/zsr_npud"
LD_LIBRARY_PATH="$D:/vendor/lib64:/system/lib64" \
ADSP_LIBRARY_PATH="$D;/vendor/lib/rfsa/adsp;/vendor/dsp/cdsp;/system/lib/rfsa/adsp" \
nohup "$D/zsr_npud" --serve --dir "$D" --opt 3 > "$D/daemon.log" 2>&1 < /dev/null &
sleep 1
ps -ef | grep zsr_npud | grep -v grep
cat "$D/daemon.log" | grep -v "qnn\[2\]" | tail -n 5
'@ | & $adb -s $Endpoint shell "su"
} finally {
    & $adb disconnect $Endpoint | Out-Null
}
