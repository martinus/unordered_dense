#!/usr/bin/env bash
# A value container that grows with realloc against std::vector, the reserved ceiling and
# segmented_map (#391). One binary per variant (realloc_vector.cpp says which macros pick it), rounds
# interleaved over every variant, one line per (variant, workload, base, round) on stdout:
#
#   <kind> <alloc> <variant> <workload> <base> <five octave points> geomean <g>
#
# kind: u64 (16 byte pair), big (72). alloc: glibc (defaults) or tame (mmap threshold 64 MB).
# variant: vector, realloc, segmented, reserved.
#
#   AB_CORE=2 AB_BUILD=/home/martinus/gra/x scripts/ab/realloc_vector.sh \
#       [-c clang++] [-k u64,big] [-a glibc,tame] [-b 250000,1000000,4000000,16000000] [-w buildfree,rss]
#       [-r rounds] [-o ops per cell] [-v variant regex]
#
# Smoke: -b 1000 -r 1 -o 10000.
set -euo pipefail
export LC_ALL=C
cxx=clang++ kinds=u64,big allocs=glibc,tame bases=250000,1000000,4000000,16000000 works=buildfree,rss rounds=1
ops=3000000 vfilter=.
while getopts "c:k:a:b:w:r:o:v:" opt; do
    case $opt in
        c) cxx=$OPTARG ;;
        k) kinds=$OPTARG ;;
        a) allocs=$OPTARG ;;
        b) bases=$OPTARG ;;
        w) works=$OPTARG ;;
        r) rounds=$OPTARG ;;
        o) ops=$OPTARG ;;
        v) vfilter=$OPTARG ;;
        *) exit 1 ;;
    esac
done
IFS=, read -r -a kind_list <<<"$kinds"
IFS=, read -r -a alloc_list <<<"$allocs"
IFS=, read -r -a base_list <<<"$bases"
IFS=, read -r -a work_list <<<"$works"

root=$(git -C "$(dirname "$0")" rev-parse --show-toplevel)
build=${AB_BUILD:?set AB_BUILD to a directory on disk, not /tmp}
mkdir -p "$build"
git -C "$root" show v4.11.0:include/ankerl/unordered_dense.h |
    sed "s/ankerl::unordered_dense/udmbase::unordered_dense/g; s/ANKERL_UNORDERED_DENSE/UDMBASE_UNORDERED_DENSE/g; s/namespace ankerl/namespace udmbase/g; s|#        include \"stl.h\"|#        include <ankerl/stl.h>|" > "$build/base411.h"
cx=$(basename "$cxx")

common=(-O3 -DNDEBUG -std=c++20 -w -DUDM_NO_ABSL -I"$build" -I"$root/include" -I"$root/test")
nbo="$build/nanobench_$cx.o"
[ -f "$nbo" ] || (cd "$build" && printf '#define ANKERL_NANOBENCH_IMPLEMENT\n#include <third-party/nanobench.h>\n' > nb.cpp && "$cxx" -O2 -DNDEBUG -std=c++20 -w -I"$root/test" -c nb.cpp -o "$nbo")

declare -A kind_id=([u64]=0 [big]=2) alloc_id=([glibc]=0 [tame]=1) variant_id=([vector]=0 [realloc]=1 [segmented]=2 [reserved]=3)
variants=()
for k in "${kind_list[@]}"; do
    for a in "${alloc_list[@]}"; do
        for v in vector realloc segmented reserved; do
            grep -Eq "$vfilter" <<<"$v" && variants+=("$k/$a/$v")
        done
    done
done

pids=()
for kav in "${variants[@]}"; do
    IFS=/ read -r k a v <<<"$kav"
    "$cxx" "${common[@]}" -DUDM_RV_KIND="${kind_id[$k]}" -DUDM_RV_TAME="${alloc_id[$a]}" -DUDM_RV_VARIANT="${variant_id[$v]}" \
        "$root/scripts/ab/realloc_vector.cpp" "$nbo" -o "$build/rv_${k}_${a}_${v}_$cx" &
    pids+=($!)
done
for p in "${pids[@]}"; do wait "$p"; done
echo "== $cx, ${#variants[@]} variants, THP $(cat /sys/kernel/mm/transparent_hugepage/enabled)" >&2

for ((r = 1; r <= rounds; r++)); do
    for b in "${base_list[@]}"; do
        for w in "${work_list[@]}"; do
            for kav in "${variants[@]}"; do
                IFS=/ read -r k a v <<<"$kav"
                line=$(${AB_CORE:+taskset -c $AB_CORE} "$build/rv_${k}_${a}_${v}_$cx" "$w" "$b" "$ops")
                echo "$k $a $v ${line}"
            done
        done
    done
done
