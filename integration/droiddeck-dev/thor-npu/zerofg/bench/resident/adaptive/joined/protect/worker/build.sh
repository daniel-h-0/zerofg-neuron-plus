#!/usr/bin/env bash
# Build only the two private skeletons. Never modify or run the suite kit.
set -euo pipefail
src=$(cd "$(dirname "$0")" && pwd)
res=$(realpath "$src/../../../..")
rpc=$(realpath "$res/../../../flow/rpc")
sdk=$(realpath "$1")
arch=${4:-v73}
[[ $arch == v73 || $arch == v81 ]]
[[ $# == 2 || ( ( $3 == --sparse || $3 == --detail ) && $# -le 4 ) ]]
mkdir "$2"
out=$(realpath "$2")
tools=("$sdk"/tools/HEXAGON_Tools/*/Tools)
bin=${tools[0]}/bin
qurt=$sdk/rtos/qurt/compute$arch/include
d="$out/work"
mkdir -p "$d"
python3 -B "$src/materialize.py" "$d/worker.cpp"
inc=(-I"$sdk/incs" -I"$sdk/incs/stddef" -I"$d")
"$sdk/ipc/fastrpc/qaic/Ubuntu/qaic" -mdll "${inc[@]}" -o "$d" "$res/resident.idl"
flags=(-m"$arch" -G0 -fpic -O3 -D__V_DYNAMIC__ -I"$qurt/qurt" -I"$qurt/posix" "${inc[@]}" -DRESIDENT_HEIGHT=1080 -I"$rpc")
if [[ ${3:-} == --sparse || ${3:-} == --detail ]]; then
    flags+=(-DZFG_SPARSE=1)
    touch "$d/sparse"
fi
if [[ ${3:-} == --detail ]]; then
    flags+=(-DZFG_DETAIL=1)
    touch "$d/detail"
fi
"$bin/hexagon-clang" "${flags[@]}" -c "$d/resident_skel.c" -o "$d/skel.o"
cxx=("$bin/hexagon-clang++" "${flags[@]}" -std=c++17 -mhvx -mhvx-length=128B -fno-exceptions -fno-rtti)
for file in tf_pool tf_power; do
    "${cxx[@]}" -c "$rpc/$file.cpp" -o "$d/$file.o"
done
"${cxx[@]}" -I"$res" -I"$src" -c "$d/worker.cpp" -o "$d/worker.o"
for arm in A B; do
    dir="$out/$arm/neuron_fg/1080"
    mkdir -p "$dir" "$d/$arm"
    lib="$dir/libresident_skel.so"
    if [ "$arm" = A ]; then
        printf 'namespace protect { extern const unsigned enabled __attribute__((visibility("hidden"))) = 0; }\n' > "$d/arm.cpp"
        "${cxx[@]}" -c "$d/arm.cpp" -o "$d/arm.o"
        readelf -rW "$d/worker.o" > "$d/relocations"
        grep -q _ZN7protect7enabledE "$d/relocations"
        "$bin/hexagon-clang++" -m"$arch" -G0 -fpic -shared -Wl,-Bsymbolic -Wl,-soname=libresident_skel.so \
            "$d/skel.o" "$d/worker.o" "$d/tf_pool.o" "$d/tf_power.o" "$d/arm.o" -nodefaultlibs \
            -Wl,-Bstatic -lc++ -lc++abi -lc_eh -lgcc -Wl,-Bdynamic -o "$lib"
    else
        python3 -B "$src/check_elf.py" "$out" --emit
    fi
    readelf -h "$lib" | grep -Ei 'machine:.*(hexagon|QUALCOMM DSP6)'
    readelf --dyn-syms -W "$lib" | awk '$7=="UND" && NF>7 {print $5,$8}' | sort > "$d/$arm/imports"
    readelf --dyn-syms -W "$lib" | awk '$7!="UND" && $8 ~ /^resident_/ {print $5,$8}' | sort > "$d/$arm/entries"
    grep -q ' resident_skel_handle_invoke$' "$d/$arm/entries"
    readelf -dW "$lib" | grep SONAME
done
diff -u "$d/A/entries" "$d/B/entries"
diff -u "$d/A/imports" "$d/B/imports"
python3 -B "$src/check_elf.py" "$out"
(cd "$out" && sha256sum {A,B}/neuron_fg/1080/libresident_skel.so | tee SHA256SUMS)
