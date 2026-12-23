# costs.sh PART...: one part of ../measurements/COST.md at a time, on the Thor, as root, with DroidDeck closed.
#
#   neuron        Neuron+ by picture size, multiplier and camera speed
#   neuron-pans   Neuron+ in eight camera movements, x2 (PAIRS=39 for the table)
#   neuron-set    Neuron+ by power level, threads and mode
#   network       ZeroSR's network on the NPU
#   upscaler      ZeroSR on the GPU by network and source size
#   upscaler-set  the same without the accumulator, with the older resolve and without sharpening
#   reallyzero    ReallyZero by picture size, multiplier and camera speed, and its steps
#
# This folder holds what build.sh made, clips/NAME.rgba (1280x720 RGBA frames in a row), chain/inHEIGHT.rgba with
# chain/labels.txt (a jittered recording and its phase labels, see ../temporal_bench), and npu/ with the QNN service.
# TURNIP names the GPU driver that DroidDeck uses. Every line is one case; "hangs" counts GPU faults during it.
# The GPU parts raise the clock's floor to the top before each case and put it back at the end. AYN's system lowers it again every
# 8 s or so, so a case runs up to five times until the clock has stayed up; the line shows the lowest clock seen.
D=$(cd "$(dirname "$0")" && pwd); K=/sys/class/kgsl/kgsl-3d0; TURNIP=${TURNIP:-$D/driver/turnip.so}; N=${PAIRS:-20}
cd "$D" || exit 1

middle='/^R/{a[n++]=$4} END{for(i=0;i<n;i++)for(j=i+1;j<n;j++)if(a[j]<a[i]){x=a[i];a[i]=a[j];a[j]=x}
    if(n)printf "%s | median %.2f p90 %.2f longest %.2f ms, %d pairs\n",t,a[int(n/2)],a[int(n*.9)],a[n-1],n; else print t " | failed"}'

neuron() {   # HEIGHT CLIP MULTIPLIER MODE THREADS LEVEL
    ADSP_LIBRARY_PATH="$D/neuron/$1;" "neuron/$1/bench" "clips/$2.rgba" 0 $((N + 1)) 1 $(($3 - 1)) "$4" "$5" "$6" 1 pair - 2>/dev/null |
        awk -v t="neuron $1 $2 x$3 mode $4 threads $5 level $6" "$middle"
}

on_gpu() {   # COMMAND...: output in log and err, lowest clock and faults in $gpu
    [ -n "$floor" ] || { floor=$(cat $K/min_pwrlevel); trap 'echo "$floor" > $K/min_pwrlevel' EXIT; trap 'exit 1' HUP INT TERM; }
    top=$(($(cat $K/max_gpuclk) / 1000000)); before=$(cat $K/snapshot/faultcount)
    for try in 1 2 3 4 5; do
        echo 0 > $K/min_pwrlevel; sleep .1
        while :; do cat $K/gpuclk; sleep .1; done > "$D/clock" & watch=$!
        LD_LIBRARY_PATH="$D/driver" TURNIP="$TURNIP" timeout 40 "$@" > "$D/log" 2> "$D/err"; code=$?
        kill $watch; wait $watch 2>/dev/null; low=$(($(sort -n "$D/clock" | head -1) / 1000000))
        [ $code -ne 0 ] || [ $low -ge $top ] && break
    done
    gpu="$low MHz, exit $code, hangs $(($(cat $K/snapshot/faultcount) - before))"
}

upscaler() {   # SOURCE_HEIGHT NAME KEY=VALUE...
    h=$1 name=$2; shift 2; mkdir -p "$D/run"; cd "$D/run" || exit 1
    on_gpu ../chain_replay "../chain/in$h.rgba" ../chain/labels.txt out.rgba size=$((h * 16 / 9))x"$h" out=1920x1080 loops=12 passes=1 "$@"
    echo "upscaler $h $name | $(grep -o '[0-9]* us a frame' "$D/err") | $(awk '/^pass/{printf "%s%s ", $2, $3}' "$D/err")| $gpu"
    : > out.rgba; cd "$D" || exit 1
}

reallyzero() {   # HEIGHT CLIP MULTIPLIER [steps]
    on_gpu "./reallyzero_${4:-plain}" "clips/$2.rgba" 0 $((N + 1)) 1 "$1" "$3" 8
    echo "reallyzero $2 | $(cut -d'|' -f1-2 "$D/log")| $gpu"
    [ "$4" = steps ] && grep df_profile "$D/err"
}

for part; do
    case $part in
    neuron) for h in 720 1080; do for c in s040 s100 walkturn; do for m in 2 3 4; do neuron $h $c $m 70 4 1; done; done; done ;;
    neuron-pans) for h in 1080 720; do for c in s040 s055 s085 s100 flick diag up walkturn; do neuron $h $c 2 70 4 1; done; done ;;
    neuron-set) for c in s040 s100; do
            for level in 1 2 3; do neuron 1080 $c 2 70 4 $level; done
            for threads in 3 2 1; do neuron 1080 $c 2 70 $threads 1; done
            for mode in 52 60 64 67 69; do neuron 1080 $c 2 $mode 4 1; done
        done ;;
    network) for net in 15 20; do LD_LIBRARY_PATH="$D/npu" ADSP_LIBRARY_PATH="$D/npu;" npu/zsr_npud --bench $net --dir "$D/npu" --runs 200 2>/dev/null; done ;;
    upscaler) for h in 540 720 810; do for g in off lite full; do upscaler $h "$g + accumulator" grid=$g; done; done ;;
    upscaler-set) for g in off lite full; do upscaler 720 "$g, spatial only" grid=$g temporal=0; done
        upscaler 720 "off + older resolve" grid=off tsr=0
        upscaler 720 "off + accumulator, no sharpening" grid=off sharp=0 ;;
    # Not s100: there ReallyZero gives up on 12 of 20 pairs and repeats the newer frame, which costs less than a drawn one.
    reallyzero) for h in 720 1080; do for c in s040 s085; do for m in 2 3 4; do reallyzero $h $c $m; done; done; done; reallyzero 1080 s085 2 steps ;;
    *) echo "no part $part"; exit 2 ;;
    esac
done
