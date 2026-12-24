#!/usr/bin/env bash
# A value container that grows with realloc against std::vector, the reserved ceiling and
# segmented_map (#391). One binary per variant (realloc_vector.cpp says which macros pick it), rounds
# interleaved over every variant, one line per (variant, workload, base, round) on stdout:
#
#   <kind> <alloc> <variant> <workload> <base> <five octave points> geomean <g>
#
# kind: u64 (16 byte pair), big (72), str (string keys), vec (a std::vector<int> per value).
# alloc: glibc (defaults) or tame (mmap threshold 64 MB).
# variant: vector, realloc, segmented, reserved, and with -R <rev> realloc_base: realloc against
# that revision's include/ (for a change to which types the container relocates), and with
# AB_VIRTUAL_VECTOR=<include dirs, colon-separated> virtual: the map on
# boost::container::virtual_vector. It needs https://github.com/joaquintides/virtual_vector's
# include/ and, ahead of the system's Boost, boostorg/container's and boostorg/move's develop
# include/ (f1c8b1d, b6d4400 and 137076b on 2026-12-14: container's next commit renamed a helper
# virtual_vector uses).
# AB_EXTRA_FLAGS goes to every compile, e.g. AB_EXTRA_FLAGS=-stdlib=libc++.
#
#   AB_CORE=2 AB_BUILD=/home/martinus/gra/x scripts/ab/realloc_vector.sh \
#       [-c clang++] [-k u64,big] [-a glibc,tame] [-b 250000,1000000,4000000,16000000] [-w buildfree,rss,maxlat]
#       [-r rounds] [-o ops per cell] [-v variant regex] [-R rev]
#
# Smoke: -b 1000 -r 1 -o 10000.
set -euo pipefail
export LC_ALL=C
cxx=clang++ kinds=u64,big allocs=glibc,tame bases=250000,1000000,4000000,16000000 works=buildfree,rss rounds=1
ops=3000000 vfilter=. base_rev=
while getopts "c:k:a:b:w:r:o:v:R:" opt; do
    case $opt in
        c) cxx=$OPTARG ;;
        k) kinds=$OPTARG ;;
        a) allocs=$OPTARG ;;
        b) bases=$OPTARG ;;
        w) works=$OPTARG ;;
        r) rounds=$OPTARG ;;
        o) ops=$OPTARG ;;
        v) vfilter=$OPTARG ;;
        R) base_rev=$OPTARG ;;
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
read -r -a extra <<<"${AB_EXTRA_FLAGS:-}"
if [ -n "$base_rev" ]; then
    rm -rf "$build/base_include" && mkdir -p "$build/base_include"
    git -C "$root" archive "$base_rev" include | tar -x -C "$build/base_include" --strip-components=1
fi

common=(-O3 -DNDEBUG -std=c++20 -w -DUDM_NO_ABSL "${extra[@]}" -I"$build")
nbo="$build/nanobench_${cx}_$(printf %s "${AB_EXTRA_FLAGS:-}" | cksum | cut -d" " -f1).o"
[ -f "$nbo" ] || (cd "$build" && printf '#define ANKERL_NANOBENCH_IMPLEMENT\n#include <third-party/nanobench.h>\n' > nb.cpp && "$cxx" -O2 -DNDEBUG -std=c++20 -w "${extra[@]}" -I"$root/test" -c nb.cpp -o "$nbo")

declare -A kind_id=([u64]=0 [str]=1 [big]=2 [vec]=3) alloc_id=([glibc]=0 [tame]=1)
declare -A variant_id=([vector]=0 [realloc]=1 [segmented]=2 [reserved]=3 [realloc_base]=1 [virtual]=4)
all_variants=(vector realloc segmented reserved)
[ -n "$base_rev" ] && all_variants+=(realloc_base)
if [ -n "${AB_VIRTUAL_VECTOR:-}" ]; then
    all_variants+=(virtual)
    IFS=: read -r -a vv_dirs <<<"$AB_VIRTUAL_VECTOR"
    for d in "${vv_dirs[@]}"; do common+=(-I"$d"); done
fi
variants=()
for k in "${kind_list[@]}"; do
    for a in "${alloc_list[@]}"; do
        for v in "${all_variants[@]}"; do
            grep -Eq "$vfilter" <<<"$v" && variants+=("$k/$a/$v")
        done
    done
done

pids=()
for kav in "${variants[@]}"; do
    IFS=/ read -r k a v <<<"$kav"
    inc="$root/include"
    [ "$v" = realloc_base ] && inc="$build/base_include"
    "$cxx" "${common[@]}" -I"$inc" -I"$root/test" -DUDM_RV_KIND="${kind_id[$k]}" -DUDM_RV_TAME="${alloc_id[$a]}" -DUDM_RV_VARIANT="${variant_id[$v]}" \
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
