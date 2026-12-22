#!/usr/bin/env bash
# small_map against map, or a header against another, over many maps of 1 to 32 entries: two
# compilers, uint64_t and std::string keys, the variants alternated in every round. Prints
# variant/first variant (below 1 is faster) per operation and size, the geomean with build, hit and
# miss counted twice, and what a build allocates. The first variant runs twice per round; "control"
# is the second run over the first and shows the noise.
#
#   AB_BUILD=/home/martinus/gra/x scripts/ab/small_map.sh [rounds] [name=map|small[:INCLUDE_DIR[:N]]...]
#
# Default: 10 rounds of map=map small=small, both from the working tree. 13 s per variant and round.
# Pinned with AB_CORE (default 2). Run quiet.sh before and after.
set -euo pipefail
rounds=${1:-10}
shift || true
root=$(git rev-parse --show-toplevel)
build=${AB_BUILD:?set AB_BUILD to a directory on disk, not /tmp}
core=${AB_CORE:-2}
variants=("$@")
[ ${#variants[@]} -gt 0 ] || variants=(map=map small=small)
mkdir -p "$build"
names=()
for v in "${variants[@]}"; do
    name=${v%%=*}
    IFS=: read -r type dir n <<<"${v#*=}"
    names+=("$name")
    flags=(-O3 -DNDEBUG -std=c++17 "-I${dir:-$root/include}" "-DINLINE_N=${n:-4}")
    [ "$type" = small ] || flags+=(-DDENSE)
    for cxx in clang++ g++; do
        for key in INT_KEY STRING_KEY; do
            "$cxx" "${flags[@]}" -D$key "$root/scripts/ab/small_map.cpp" -o "$build/$name.$cxx.$key" &
        done
    done
    for key in INT_KEY STRING_KEY; do
        g++ "${flags[@]}" -D$key -DCOUNT_ALLOC "$root/scripts/ab/small_map.cpp" -o "$build/$name.alloc.$key" &
    done
done
wait
for name in "${names[@]}"; do
    for key in INT_KEY STRING_KEY; do
        echo "$name $key: $("$build/$name.alloc.$key" | sed 's/^alloc\.//; s/ /:/' | tr ' \n' '/ ')"
    done
done
raw="$build/raw.txt"
: >"$raw"
for ((i = 0; i < rounds; ++i)); do
    for v in "${names[@]}" control; do
        bin=$v
        [ "$v" != control ] || bin=${names[0]}
        for cxx in clang++ g++; do
            for key in INT_KEY STRING_KEY; do
                taskset -c "$core" "$build/$bin.$cxx.$key" time | sed "s/^/$v $cxx.$key./" >>"$raw"
            done
        done
    done
done
python3 - "$raw" "${names[@]}" control <<'PY'
import collections, math, statistics, sys

names = sys.argv[2:]
cells = collections.defaultdict(list)
for line in open(sys.argv[1]):
    name, metric, value = line.split()
    cells[name, metric].append(float(value))
median = {k: statistics.median(v) for k, v in cells.items()}
metrics = list(dict.fromkeys(m for _, m in cells))
ops = list(dict.fromkeys(m.split(".")[2] for m in metrics))
sizes = list(dict.fromkeys(m.split(".")[3] for m in metrics))


def ratio(name, wanted):
    log = weight = 0
    for m in metrics:
        if wanted(*m.split(".")):
            w = 2 if m.split(".")[2] in ("build", "hit", "miss") else 1
            log += w * math.log(median[name, m] / median[names[0], m])
            weight += w
    return math.exp(log / weight)


for name in names[1:]:
    print(f"\n{name}/{names[0]}, below 1 is faster: all {ratio(name, lambda *a: True):.3f}", end="")
    for c in ("clang++", "g++"):
        for k in ("INT_KEY", "STRING_KEY"):
            print(f"  {c} {k} {ratio(name, lambda C, K, *a: (C, K) == (c, k)):.3f}", end="")
    print()
    if name == "control":
        continue
    print("%-8s" % "" + "".join("%7s" % s for s in sizes) + "    all")
    for o in ops:
        row = [ratio(name, lambda C, K, O, S, T: (O, S) == (o, s)) for s in sizes]
        print("%-8s" % o + "".join("%7.2f" % r for r in row) + "%7.2f" % ratio(name, lambda C, K, O, *a: O == o))
    print("%-8s" % "all" + "".join("%7.2f" % ratio(name, lambda C, K, O, S, T: S == s) for s in sizes))
PY
