#Requires -Version 7.0
# Lab only. Read handoff, reserve Thor, verify Kit startup and check for active users first.
# Uses only a fresh, short-lived directory plus two private child descriptors.
# Turnip resolves to 1920x1080. For 75% use video_input.py --height 810 and
# -Turnip 1.7.0 -Height 810 -Cases npu60 -EarlyFold -SameSource -AsyncSource.
# Supply matching --width and -Width to replay a non-16:9 source.
param(
    [Parameter(Mandatory)][string]$OutputRoot,
    [Parameter(Mandatory)][string]$Fixture,
    [ValidateRange(4,128)][int]$Frames=4,
    [ValidateRange(64,1080)][int]$Height=720,
    [ValidateRange(2,600)][int]$Runs=160,
    [switch]$TemporalDetail,
    [switch]$EarlyFold,
    [switch]$SameSource,
    [switch]$AsyncSource,
    [switch]$Sequence,
    [switch]$IdleOnly,
    # Opt in to this build's matching compiled SR graph, never the installed app's.
    [ValidatePattern('^[a-fA-F0-9]{64}$')][string]$CandidateContext,
    [string[]]$Cases='3-2-70',
    [ValidateSet('1.2.0-thor','1.6.0','1.7.0')][string]$Turnip,
    [ValidateRange(64,1920)][int]$Width
)
$ErrorActionPreference='Stop'
$t=(Resolve-Path -LiteralPath $OutputRoot).Path
$ws=(Resolve-Path "$PSScriptRoot\..\..\..\..").Path
$Tag=[guid]::NewGuid().ToString('N')
$cfg=Get-Content "$ws/config/thor.json" -Raw|ConvertFrom-Json
$kit=$cfg.android.aynram.kit_package
# with-device supplies its own adb inside the block. The final socket
# inventory runs in this scope and must also accept an absolute Linux path.
$adb=$cfg.paths.adb
if (![IO.Path]::IsPathRooted($adb)) { $adb=Join-Path $ws $adb }
$caseText=$Cases -join ','
$tasks=$caseText.Split(',')
if(!$PSBoundParameters.ContainsKey('Width')){$Width=[Math]::Floor($Height*16/9)}
$size="${Width}x${Height}"
$continuous=$size -notin '960x540','1280x720'
if($size -eq '1920x1080'){throw 'replay requires an upscale'}
if($continuous -and !$Turnip){throw 'pair_probe supports only 960x540 and 1280x720'}
if($continuous -and $CandidateContext){throw 'continuous replay builds its graph at runtime'}
$sampleCount=if($Sequence){12}else{1}
if($Sequence -and (!$Turnip -or $caseText -match '60j' -or $Frames -lt 24)){throw 'sequence scoring requires at least 24 real inputs without a synthetic phase'}
if($TemporalDetail -and (!$Turnip -or $caseText -notmatch '60j')){throw 'temporal detail requires a 60j Turnip case'}
if($AsyncSource -and !$SameSource){throw 'async source requires -SameSource'}
if($SameSource -and !$EarlyFold){throw 'same source requires -EarlyFold'}
if($EarlyFold -and (!$Turnip -or @($tasks | Where-Object {$_ -cnotmatch '^npu'}).Count)){
    throw 'early fold requires only paired SR and Neuron+ Turnip cases'
}
if(!$Turnip -and $Frames -gt 32){throw 'pair_probe supports up to 32 sources'}
$pattern='\A(1-[01]|3-[02])-(69|70)\z'
if($Turnip){
    $inputArg=if($continuous){" $size"}else{" $Height"}
    if($Sequence){$inputArg+=' sequence'}
    $pattern='\A(?:(npu|off|lite)(60j?|queue)?(m69)?|sr(npu(wait)?|off|lite|full|limited)(60j?)?)\z'
    $app=(Get-Content "$ws/config/thor_droiddeck_npu.json" -Raw | ConvertFrom-Json).package
    if($app -notmatch '^[a-z0-9.]+$'){throw 'invalid application'}
    $driver="/data/user/0/$app/files/graphics_driver/DD-Turnip_v$Turnip/libvulkan_freedreno.so"
    $digest=@{
        '1.2.0-thor'='d51170d542060a05097c9efb308aa53b029bd2de47819b506f8d06ea1baef49b'
        '1.6.0'='cd2ff6c0cfbb46ecd3516e2f68c4575aa10593c978c6c5effd882029e21c77d3'
        '1.7.0'='ae808df4c4377d61087b12523500593a57af52c82f42373d610371fa0d15c4c8'
    }[$Turnip]
}
if(@($tasks | Sort-Object -Unique).Count -ne $tasks.Count -or
   @($tasks | Where-Object { $_ -cnotmatch $pattern }).Count) {throw 'invalid or duplicate cases'}
$target=if($continuous){'continuous'}elseif($Height -eq 720){'zerosr15'}else{'zerosr20'}
$graphName="$($target)_opt3.ctx"
$graph="$ws\staging\jitter_trial\npu_sr\ctx\$graphName"
if ($CandidateContext) {
    $graph="$t\npu_sr\ctx\$graphName"
    if ((Get-FileHash -LiteralPath $graph).Hash -ne $CandidateContext) { throw 'unexpected candidate graph' }
}
$base=Join-Path $t "run-$Tag"
$remote="/data/local/tmp/zero-pair-$Tag"
New-Item -ItemType Directory -Path $base | Out-Null
$bundle=Join-Path $base 'payload'
foreach($sub in @('npu_sr','neuron_fg\1080')){New-Item -ItemType Directory -Path "$bundle\$sub" -Force | Out-Null}
$probe=if($Turnip){'turnip_replay'}else{'pair_probe'}
if($Turnip){
    New-Item -ItemType Directory -Path "$bundle/driver"|Out-Null
    Copy-Item -LiteralPath "$t/replay/libc++_shared.so" -Destination "$bundle/driver"
    . "$PSScriptRoot/turnip_hooks.ps1"
    foreach($hook in Get-ZeroTurnipHooks "$t/native/build"){
        Copy-Item -LiteralPath "$t/native/build/adrenotools/src/hook/lib$hook.so" -Destination "$bundle/driver"
    }
    foreach($case in $tasks){
        $grid=$case -replace '^sr','' -replace '(wait)?(60j?|queue)?(m69)?$',''
        if ($grid -eq 'limited') { $grid='lite' }  # test a device created without extended formats
        $mode=if($case.EndsWith('m69')){69}else{70}
        $backend=if($case.StartsWith('sr')){'off'}else{'neuron'}
        $sync=[int]$case.Contains('wait')
        $temporal=[int]$case.Contains('60j')
        $conf=@('enable=1','mode=1',"grid=$grid","fg=$backend",'fg_force_mult=2',"neuron_mode=$mode",'neuron_workers=4','shm=ledger.bin','autoskip_file=skip.state',"npu_sync=$sync",'auto_skip_taa=1')
        $detail=[int]($TemporalDetail -and $temporal)
        if($EarlyFold){$conf+='early_fold=1'}
        if($SameSource){$conf+='same_source=1'}
        if($AsyncSource){$conf+='async_source=1'}
        $conf+=@("temporal=$temporal","temporal_detail=$detail")
        # The 60j phase fixture labels clips that were never jittered, to test
        # the lock plumbing. The jitter check would rightly hold them spatial.
        if($temporal){$conf+='verify_jitter=0'}
        [IO.File]::WriteAllLines("$bundle/$case.conf",$conf)
    }
    "$driver $digest"|Set-Content "$base/driver.txt"
}
foreach($path in @($probe,'npu_sr\zsr_npud','neuron_fg\owner1080','neuron_fg\1080\libresident_skel.so')){
    Copy-Item -LiteralPath "$t\$path" -Destination "$bundle\$path"
}
if($continuous){
    $workerHash=(Get-FileHash -LiteralPath "$bundle\npu_sr\zsr_npud").Hash.ToLowerInvariant()
    $context=[ordered]@{model=$target;input=$size;worker_sha256=$workerHash}
}else{
    New-Item -ItemType Directory -Path "$bundle\npu_sr\ctx" | Out-Null
    Copy-Item -LiteralPath $graph -Destination "$bundle\npu_sr\ctx"
    $graphHash=(Get-FileHash -LiteralPath "$bundle\npu_sr\ctx\$graphName").Hash.ToLowerInvariant()
    if ($CandidateContext -and $graphHash -ne $CandidateContext) { throw 'candidate graph changed while copying' }
    $context=[ordered]@{model=$target;candidate=[bool]$CandidateContext;sha256=$graphHash}
}
$context | ConvertTo-Json | Set-Content -LiteralPath "$base/context.json"
foreach($lib in @('libQnnHtp.so','libQnnHtpV73Stub.so','libQnnHtpV73Skel.so','libQnnSystem.so')){
    Copy-Item -LiteralPath "$ws\staging\thor_npu\qnn\$lib" -Destination "$bundle\npu_sr"
}
foreach($k in 0..($Frames-1)){
    $name=if($Turnip){'in_{0:00}.rgba' -f $k}else{"frame$k"}
    $bytes=if($Turnip){$Width*$Height*4}else{8294400 + $Width*$Height}
    $frame=Get-Item -LiteralPath "$Fixture\$name"
    if($frame.Length -ne $bytes){throw "incorrect fixture: $name"}
    Copy-Item -LiteralPath $frame.FullName -Destination "$bundle\$name"
}
$hashes=@(Get-ChildItem $bundle -File -Recurse | ForEach-Object {
   (Get-FileHash $_.FullName).Hash.ToLower()+'  '+[IO.Path]::GetRelativePath($bundle,$_.FullName).Replace('\','/')
})
[IO.File]::WriteAllText("$bundle/sums",(($hashes -join [char]10)+[char]10))
Write-Output "Local records: $base"
& "$ws/tools/thor-npu/with-device.ps1" -WaitMinutes 1 -Work {
    $serial=$env:THOR_NPU_SERIAL
    function Invoke-ProbeShell([string]$content) {
        $raw=($content.Replace([string][char]13,'') | & $adb -s $serial shell su 2>&1 | Out-String).Trim()
        if($LASTEXITCODE){throw "shell failed $LASTEXITCODE $raw"}
        $raw
    }
    $pre=@'
set -e
boot=$(cut -c1-8 /proc/sys/kernel/random/boot_id)
test "$(cat /data/local/thor-npu/started)" = "$boot"
test "$(cat /proc/sys/kernel/printk_delay)" = 0
test -d /sys/module/thor_npu
test "$(cat /sys/class/remoteproc/remoteproc3/state)" = running
test "$(cat /sys/class/remoteproc/remoteproc3/recovery)" = enabled
prefs=/data/user/0/__KIT__/shared_prefs/automatic_activation.xml
grep -q 'name="firmware"' "$prefs"
grep -q "name=\"confirmed_boot\">$boot<" "$prefs"
grep -q 'Last automatic start verified' "$prefs"
pidof kmsgtap >/dev/null
log=$(ls -t /data/local/tmp/thor_npu/watch/kmsg* | head -1)
test -n "$log"
# Bursts of driver messages can fill a 250-line window between beats.
# Check the actual heartbeat age, not just the file write time.
beat=$(tail -n 4096 "$log" | grep -e '^-- beat ' | tail -1)
then_up=$(echo "$beat" | sed -n 's/^-- beat .* up=\([0-9]*\)\..*/\1/p')
now_up=$(cut -d. -f1 /proc/uptime)
test -n "$then_up"
test "$now_up" -ge "$then_up"
test $((now_up-then_up)) -lt 12
echo "$beat"
age=$(($(date +%s)-$(stat -c %Y "$log")))
test $age -lt 12
if pidof owner720 owner1080 wineserver pair_probe turnip_replay >/dev/null; then echo busy;exit 4;fi
if grep -E 'thor_jitter_zsr_npu|thor_neuron_fg' /proc/net/unix | grep -v '00010000 0005 01 '; then echo client_busy;exit 5;fi
echo ready boot=$boot zsr=$(pidof zsr_npud) existing_neuron=$(pidof neuron_npud) delay=$(cat /proc/sys/kernel/printk_delay)
'@
    $pre=$pre.Replace('__KIT__',$kit)
    # A KGSL recovery can leave a live compositor and even a PASS receipt.
    # Keep the fault check independent of the optional launcher check.
    $pre += [char]10 + @'
if grep -Eqi 'GPU PAGE FAULT|GPU hang detected|CP AHB bus error|kgsl.*fault|subsys.*restart|panic|cdsp.*crash' "$log"; then
    echo 'device fault'; exit 7
else
    test "$?" -eq 1
fi
'@
    if ($IdleOnly) {
        $homePackage=$cfg.android.packages.cocoon
        if ($homePackage -notmatch '^[A-Za-z0-9_.]+$') { throw 'missing launcher' }
        $pre += [char]10 + @'
focus=$(dumpsys window displays | grep 'mFocusedApp=')
test -n "$focus"
if echo "$focus" | grep -vF '__HOME__/' | grep -vq 'mFocusedApp=null'; then
    echo 'user active'; exit 6
fi
'@.Replace('__HOME__',$homePackage)
    }
    $before=Invoke-ProbeShell ($pre+"`ntest ! -e '$remote' && test ! -L '$remote' && echo unused")
    $before | Set-Content "$base/before.txt"
    $before
    if($before -notmatch 'unused' -or $before -notmatch 'beat .*cdsp=(running|\?) nsp=[0-9]' -or $before -notmatch 'ready boot='){throw 'preflight'}
    "Only new path $remote. Remove named files in sums, mid.rgba, real.rgba, ledger.bin, skip.state, skip.state.tmp, compositor.conf, driver/libvulkan_freedreno.so, driver/temp/0_patched.so and these empty directories at end. No service changes." | Set-Content "$base/rollback.txt"
    & $adb -s $serial shell "mkdir -m 700 $remote"
    if($LASTEXITCODE){throw 'temporary directory'}
    try{
        & $adb -s $serial push "$bundle/." "$remote/" 2>&1 | Out-Null
        if($LASTEXITCODE){throw 'adb push'}
        Invoke-ProbeShell "set -e; cd '$remote'; sha256sum -c sums >/dev/null; chmod 700 $probe npu_sr/zsr_npud neuron_fg/owner1080; echo verified"
        if($Turnip){
            Invoke-ProbeShell "set -e; cd '$remote'; cp '$driver' driver/libvulkan_freedreno.so; echo '$digest  driver/libvulkan_freedreno.so' | sha256sum -c -; chmod 700 driver/*.so"
        }
        foreach($case in $tasks){
            # Do not run the rest of the matrix after a device reset or hang.
            $health = Invoke-ProbeShell $pre
            if ((($before -split '\r?\n' -match '^ready boot=') -join '') -cne
                (($health -split '\r?\n' -match '^ready boot=') -join '')) {throw 'device changed between cases'}
            $profile,$overlap,$mode=$case.Split('-')
            $logfile="$base/$case.log"
            $cmd="cd '$remote' && test `"`$(cat /proc/sys/kernel/printk_delay)`" = 0 && timeout 45 ./pair_probe $Height $profile $overlap $Runs $mode $Frames 2>&1"
            if($Turnip){
                $cmd="cd '$remote' && cp $case.conf compositor.conf && : > ledger.bin && : > skip.state && test `"`$(cat /proc/sys/kernel/printk_delay)`" = 0 && timeout 45 ./turnip_replay $Frames $Runs $case$inputArg 2>&1"
            }
            $cmd | & $adb -s $serial shell su *> $logfile
            $rc=$LASTEXITCODE
            Get-Content $logfile | Where-Object {$_ -match '(^HTP ready|^both |^PASS|^FAIL|failed|error|^residual|^sample=|^input=|^owner )'} | Select-Object -Last 12
            $unit=if($case.StartsWith('sr')){'frames'}else{'pairs'}
            if($rc -or !(Select-String -Path $logfile -Pattern "^PASS $unit=$Runs$")){Get-Content $logfile -Tail 8;throw "probe $case failed, rc=$rc"}
            if($Turnip){
                $sizing=@(Select-String -LiteralPath $logfile -Pattern '^input=' -CaseSensitive)
                $suffix=if($continuous){' continuous=1'}else{''}
                if($sizing.Count -ne 1 -or $sizing[0].Line -cnotmatch "^input=$size output=1920x1080 temporal_detail=[01]$suffix$"){
                    throw "wrong or missing input size in $case"
                }
                $fold=@(Select-String -LiteralPath $logfile -Pattern '^early_fold ' -CaseSensitive)
                $current=@(Select-String -LiteralPath $logfile -Pattern '^same_source ' -CaseSensitive)
                if ($SameSource) {
                    if ($current.Count -ne 1 -or $fold.Count -ne 1 -or
                        $current[0].Line -cne $fold[0].Line.Replace('early_fold ','same_source ')) {
                        throw "missing current-source receipt in $case"
                    }
                    $current[0].Line
                } elseif ($current.Count) { throw "unexpected current-source receipt in $case" }
                $parallel=@(Select-String -LiteralPath $logfile -Pattern '^async_source ' -CaseSensitive)
                if ($AsyncSource) {
                    if ($parallel.Count -ne 1 -or
                        $parallel[0].Line -cnotmatch '^async_source requested=1 enabled=1 submitted=([1-9][0-9]*) applied=([0-9]+) missed=([0-9]+)$' -or
                        [int]$Matches[1] -ne ([int]$Matches[2]+[int]$Matches[3]) -or
                        [int]$Matches[1] -gt [int]($current[0].Line.Split('=')[-1])) {
                        throw "missing or incomplete timeline receipt in $case"
                    }
                    $parallel[0].Line
                } elseif ($parallel.Count) { throw "unexpected timeline receipt in $case" }
                if ($EarlyFold -or $fold.Count) {
                    $receipt=if($EarlyFold){'^early_fold requested=1 submitted=[1-9][0-9]*$'}else{'^early_fold requested=0 submitted=0$'}
                    if($fold.Count -ne 1 -or $fold[0].Line -cnotmatch $receipt){throw "unexpected early fold activity in $case"}
                    $fold[0].Line
                }
                Get-Content $logfile|Where-Object {$_ -match '^(driver|grid|sequence)='}
                $pictures=if($unit -eq 'frames'){@('real')}else{@('real','mid')}
                foreach($image in $pictures){
                    Invoke-ProbeShell "chmod 644 '$remote/$image.rgba'"
                    & $adb -s $serial pull "$remote/$image.rgba" "$base/$case-$image.rgba" 2>&1 | Out-Null
                    if($LASTEXITCODE -or (Get-Item "$base/$case-$image.rgba").Length -ne (8294400*$sampleCount)){throw 'replay readback'}
                }
                continue
            }
            Invoke-ProbeShell "chmod 644 '$remote/mid.rgba'"
            & $adb -s $serial pull "$remote/mid.rgba" "$base/$case.rgba" 2>&1 | Out-Null
            if($LASTEXITCODE -or (Get-Item "$base/$case.rgba").Length -ne (8294400 * (1+7*[int]($Frames -gt 8)))){throw 'readback'}
        }
    }finally{
        $names=@('mid.rgba','sums')+@($hashes | ForEach-Object {($_ -split '  ')[1]})
        $extra=''
        if($Turnip){
            $names+=@('real.rgba','ledger.bin','skip.state','skip.state.tmp','compositor.conf','driver/libvulkan_freedreno.so','driver/temp/0_patched.so')
            $extra='if test -d driver/temp; then rmdir driver/temp; fi; rmdir driver;'
        }
        if(!$continuous){$extra+=' rmdir npu_sr/ctx;'}
        if(@($names|Where-Object {$_ -notmatch '^[a-zA-Z0-9_+./]+$' -or $_.Contains('..') -or $_.StartsWith('/')}).Count){throw 'path guard'}
        Invoke-ProbeShell "set -e; cd '$remote'; test `"`$(pwd -P)`" = '$remote'; rm -f $($names -join ' '); $extra rmdir neuron_fg/1080 npu_sr neuron_fg; cd /; rmdir '$remote'; test ! -e '$remote'; echo removed"
        $after=Invoke-ProbeShell $pre
        $after | Set-Content "$base/after.txt"
        if($after -notmatch 'ready boot=' -or $after -notmatch 'beat ' -or
           (($before -split '\r?\n' -match '^ready boot=') -join '') -ne (($after -split '\r?\n' -match '^ready boot=') -join '')){throw 'postflight state changed'}
        $after
    }
}
& $adb devices
