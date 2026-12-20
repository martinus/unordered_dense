#!/bin/bash
# The score's churn workload alone, one header per binary, several source trees alternated.
#
#   scripts/ab/churn_rounds.sh [-c COMPILER] [-r ROUNDS] [-b] <base tree> <candidate tree>...
#
# A tree is any directory with include/ankerl/unordered_dense.h (a worktree, a `git archive`, a copy
# with a patch applied). Each is compiled with churn_rounds.cpp into its own binary, and the rounds
# alternate the binaries so drift cannot land on one of them. -b adds 800000 entries to 50000.
# AB_BUILD holds the binaries and rounds.txt; AB_CORE pins (or run the whole script under
# `cputune run -c 2 --`, which also locks the core's clock).
#
# Prints, per key type and size, the base's median ns and instructions per round, and for each
# candidate median-ns/base and instructions/base: below 1.00 is faster. Instructions are
# deterministic; a time ratio within 1-2% of 1.00 at equal instructions is code layout.
set -euo pipefail
export LC_ALL=C
cxx=clang++ rounds=5 big=
while getopts "c:r:b" opt; do
    case $opt in
        c) cxx=$OPTARG ;;
        r) rounds=$OPTARG ;;
        b) big=big ;;
        *) exit 1 ;;
    esac
done
shift $((OPTIND - 1))
[ $# -ge 2 ] || { echo "usage: $0 [-c COMPILER] [-r ROUNDS] [-b] <base tree> <candidate tree>..." >&2; exit 1; }
root=$(git -C "$(dirname "$0")" rev-parse --show-toplevel)
build=${AB_BUILD:-$(mktemp -d)}
mkdir -p "$build"
: > "$build/rounds.txt"

i=0
for tree in "$@"; do
    "$cxx" -O3 -DNDEBUG -std=c++17 -I"$tree/include" -I"$root/test" "$root/scripts/ab/churn_rounds.cpp" \
        "$root/test/app/nanobench.cpp" -o "$build/churn_$i"
    i=$((i + 1))
done

for r in $(seq "$rounds"); do
    for j in $(seq 0 $((i - 1))); do
        ${AB_CORE:+taskset -c $AB_CORE} "$build/churn_$j" $big | awk -v j="$j" -v r="$r" '{print r, j, $1, $2, $4, $6}' >> "$build/rounds.txt"
    done
done

awk -v n="$i" '
function median(s,   a, k, t, m) { m = split(s, a, " "); for (k = 2; k <= m; k++) { t = a[k]; for (q = k - 1; q > 0 && a[q] > t; q--) a[q + 1] = a[q]; a[q + 1] = t }
                                    return m % 2 ? a[(m + 1) / 2] : (a[m / 2] + a[m / 2 + 1]) / 2 }
{ key = $3 " " $4; ns[key, $2] = ns[key, $2] " " $5; ins[key, $2] = $6; if (!(key in seen)) { seen[key] = 1; order[++k] = key } }
END {
    printf "%-18s %10s %10s", "", "base ns", "base ins"
    for (j = 1; j < n; j++) printf "   cand%d ns  cand%d ins", j, j
    printf "\n"
    for (o = 1; o <= k; o++) {
        key = order[o]; b = median(ns[key, 0])
        printf "%-18s %10.2f %10.2f", key, b, ins[key, 0]
        for (j = 1; j < n; j++) printf "   %8.3f  %9.4f", median(ns[key, j]) / b, ins[key, j] / ins[key, 0]
        printf "\n"
    }
    print "(candidate over base, median of the rounds: below 1.00 is faster)"
}' "$build/rounds.txt"
