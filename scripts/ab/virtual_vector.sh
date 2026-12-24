#!/usr/bin/env bash
# push_back into a bare vector: std::vector, realloc_vector, boost::container::virtual_vector and a
# reserved std::vector (virtual_vector.cpp). One binary per variant, rounds interleaved, one line per
# (variant, workload, base, round) in realloc_vector.sh's format, so realloc_vector_table.py reads it:
#
#   <kind> glibc <variant> <workload> <base> <five octave points> geomean <g>
#
# kind: int (4 byte), u64 (16 byte pair), big (72). variant: vector, realloc, virtual, reserved.
# AB_VIRTUAL_VECTOR: include dirs, colon-separated, as realloc_vector.sh takes them.
#
#   AB_CORE=2 AB_BUILD=/home/martinus/gra/x AB_VIRTUAL_VECTOR=... scripts/ab/virtual_vector.sh \
#       [-c clang++] [-k int,u64,big] [-b 10000,250000,1000000,4000000,16000000] [-w buildfree,maxlat,rss]
#       [-r rounds] [-o elements per cell]
#
# Smoke: -b 1000 -r 1 -o 10000.
set -euo pipefail
export LC_ALL=C
cxx=clang++ kinds=int,u64,big bases=10000,250000,1000000,4000000,16000000 works=buildfree,maxlat,rss rounds=1
ops=30000000
while getopts "c:k:b:w:r:o:" opt; do
    case $opt in
        c) cxx=$OPTARG ;;
        k) kinds=$OPTARG ;;
        b) bases=$OPTARG ;;
        w) works=$OPTARG ;;
        r) rounds=$OPTARG ;;
        o) ops=$OPTARG ;;
        *) exit 1 ;;
    esac
done
IFS=, read -r -a kind_list <<<"$kinds"
IFS=, read -r -a base_list <<<"$bases"
IFS=, read -r -a work_list <<<"$works"

root=$(git -C "$(dirname "$0")" rev-parse --show-toplevel)
build=${AB_BUILD:?set AB_BUILD to a directory on disk, not /tmp}
vv=${AB_VIRTUAL_VECTOR:?set AB_VIRTUAL_VECTOR to the include dirs virtual_vector needs, see realloc_vector.sh}
mkdir -p "$build"
cx=$(basename "$cxx")

common=(-O3 -DNDEBUG -std=c++20 -w -I"$root/include" -I"$root/test" -I"$root/scripts/ab")
IFS=: read -r -a vv_dirs <<<"$vv"
for d in "${vv_dirs[@]}"; do common+=(-I"$d"); done
nbo="$build/nanobench_$cx.o"
[ -f "$nbo" ] || (cd "$build" && printf '#define ANKERL_NANOBENCH_IMPLEMENT\n#include <third-party/nanobench.h>\n' > nb.cpp && "$cxx" -O2 -DNDEBUG -std=c++20 -w -I"$root/test" -c nb.cpp -o "$nbo")

declare -A kind_id=([int]=0 [u64]=1 [big]=2) variant_id=([vector]=0 [realloc]=1 [virtual]=2 [reserved]=3)
variants=()
for k in "${kind_list[@]}"; do
    for v in vector realloc virtual reserved; do
        variants+=("$k/$v")
    done
done

pids=()
for kv in "${variants[@]}"; do
    IFS=/ read -r k v <<<"$kv"
    "$cxx" "${common[@]}" -DUDM_VV_KIND="${kind_id[$k]}" -DUDM_VV_VARIANT="${variant_id[$v]}" \
        "$root/scripts/ab/virtual_vector.cpp" "$nbo" -o "$build/vv_${k}_${v}_$cx" &
    pids+=($!)
done
for p in "${pids[@]}"; do wait "$p"; done
echo "== $cx, ${#variants[@]} variants, THP $(cat /sys/kernel/mm/transparent_hugepage/enabled)" >&2

for ((r = 1; r <= rounds; r++)); do
    for b in "${base_list[@]}"; do
        for w in "${work_list[@]}"; do
            for kv in "${variants[@]}"; do
                IFS=/ read -r k v <<<"$kv"
                line=$(${AB_CORE:+taskset -c $AB_CORE} "$build/vv_${k}_${v}_$cx" "$w" "$b" "$ops")
                echo "$k glibc $v ${line}"
            done
        done
    done
done
