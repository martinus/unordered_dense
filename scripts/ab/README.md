# Measurement harnesses

Everything in `scripts/ab/`: what each script measures, how to run it, and how to read what it
prints. The rules all of them follow are in [Before timing anything](#before-timing-anything). What
was measured with them is in `notes/index-design.md`. The dated results this file still carries
are at the end, under [Older results](#older-results-dated-findings).

## Contents

1. [Which harness answers which question](#which-harness-answers-which-question)
2. [Before timing anything](#before-timing-anything)
   - [Is the machine quiet](#is-the-machine-quiet)
   - [Environment variables](#environment-variables)
   - [Which way each ratio points](#which-way-each-ratio-points)
   - [Measurement rules](#measurement-rules)
3. [Header against header](#header-against-header)
   - [`run.sh`, paired in one process](#runsh-paired-in-one-process)
   - [Why an octave of sizes and not one size](#why-an-octave-of-sizes-and-not-one-size)
   - [Fifty points draw it, five average it out](#fifty-points-draw-it-five-average-it-out)
   - [`solo.sh`, `perwl.sh` and `same_binary.sh`](#solosh-perwlsh-and-same_binarysh)
4. [Header patches, one variant per binary](#header-patches-one-variant-per-binary)
   - [`back_pointer.sh`: any patch, per operation, across sizes](#back_pointersh-any-patch-per-operation-across-sizes)
   - [`drift_variants.sh`](#drift_variantssh)
   - [`rehash_size.sh`: the rehash pipeline against table size](#rehash_sizesh-the-rehash-pipeline-against-table-size)
   - [`erase_bulk.sh`: `erase_if` and `erase(first, last)` (#388)](#erase_bulksh-erase_if-and-erasefirst-last-388)
   - [`load_factor.sh`: the default maximum load factor, swept](#load_factorsh-the-default-maximum-load-factor-swept)
   - [`prefetch_index.sh` and `place_inline.sh`](#prefetch_indexsh-and-place_inlinesh)
   - [`probe_sequence.py` and `probe_sequence.sh` (#355)](#probe_sequencepy-and-probe_sequencesh-355)
   - [`teardown_order.sh`](#teardown_ordersh)
   - [`churn_rounds.sh`: the score's churn alone, several trees](#churn_roundssh-the-scores-churn-alone-several-trees)
   - [`move_home.sh` and `window.sh`](#move_homesh-and-windowsh)
5. [Against other maps](#against-other-maps)
   - [`maps.sh`](#mapssh)
   - [Whose hash](#whose-hash)
   - [`maps_one.sh`](#maps_onesh)
   - [`bench_readme.sh`](#bench_readmesh)
   - [`hash_others.sh`](#hash_otherssh)
   - [`data/`](#data)
6. [Mechanism and counters](#mechanism-and-counters)
   - [`try_emplace_hit.sh`](#try_emplace_hitsh)
   - [`probe_length.sh`](#probe_lengthsh)
   - [`value_prefetch.sh` (#229)](#value_prefetchsh-229)
   - [`latency.cpp`: throughput is not latency](#latencycpp-throughput-is-not-latency)
   - [`find_segmented.sh` (#312)](#find_segmentedsh-312)
   - [The spill trap and the caller corpus](#the-spill-trap-and-the-caller-corpus)
   - [`placement.cpp` and `lookup_fills.cpp`](#placementcpp-and-lookup_fillscpp)
   - [`perf` on one workload](#perf-on-one-workload)
7. [Charts and `doc/`](#charts-and-doc)
   - [`regen.sh`: all of it](#regensh-all-of-it)
   - [What is tracked under `doc/`](#what-is-tracked-under-doc)
   - [`sweep.cpp`: cost against table size](#sweepcpp-cost-against-table-size)
   - [Four graphs, if you only get four](#four-graphs-if-you-only-get-four)
   - [`valuesize.cpp`, `memory.cpp` and `hash.cpp`](#valuesizecpp-memorycpp-and-hashcpp)
   - [Drawing: `plot.py`, `mapsplot.py`, `dashboard.py`, `diagrams.py`](#drawing-plotpy-mapsplotpy-dashboardpy-diagramspy)
   - [`alloc_timeline.sh`: memory against time](#alloc_timelinesh-memory-against-time)
8. [Per-issue harnesses](#per-issue-harnesses)
9. [Real applications, re-run](#real-applications-re-run)
10. [Older results (dated findings)](#older-results-dated-findings)

## Which harness answers which question

| question | harness |
|---|---|
| does a header change move the score by about 10% or more, inlining untouched | [`run.sh`](#runsh-paired-in-one-process) |
| anything touching inlining, a function's size, a template boundary, or under 10% | [`solo.sh` then `perwl.sh`](#solosh-perwlsh-and-same_binarysh) |
| an environment setting: page size, allocator tunable, governor | [`same_binary.sh`](#solosh-perwlsh-and-same_binarysh) |
| a header patch, per operation, across table sizes | [`back_pointer.sh` with `AB_PATCH`](#back_pointersh-any-patch-per-operation-across-sizes) |
| what a churned table does about its drift | [`drift_variants.sh`](#drift_variantssh), [`probe_length.sh`](#probe_lengthsh) |
| this map against every other map, one shared hash | [`maps.sh`](#mapssh), then [`maps_one.sh`](#maps_onesh) for counters |
| this map against every other map, each in its own configuration | [`bench_readme.sh`](#bench_readmesh) |
| what a string hash costs, throughput and latency | [`hash_others.sh`](#hash_otherssh), [`hash.cpp`](#valuesizecpp-memorycpp-and-hashcpp) |
| the mechanism: instructions, cycles, misses | [`maps_one.sh`](#maps_onesh), [`try_emplace_hit.sh`](#try_emplace_hitsh), [`find_segmented.sh`](#find_segmentedsh-312), [`perf`](#perf-on-one-workload) |
| a dependent chain of lookups against independent ones | [`latency.cpp`](#latencycpp-throughput-is-not-latency) |
| what an insert inlines into its caller | [`caller_corpus.sh`](#the-spill-trap-and-the-caller-corpus), [`shape_search/`](#shape_search-310) |
| cost against table size, the charts in `doc/` | [`regen.sh`](#regensh-all-of-it) |
| bytes held over time while a map fills | [`alloc_timeline.sh`](#alloc_timelinesh-memory-against-time) |
| one issue's question | [the per-issue table](#per-issue-harnesses) |
| does it hold in a real program | [`osrm/`, `valhalla/`, `web-ifc/`, Redpanda, MySQL](#real-applications-re-run) |
| is the machine quiet enough to time anything | [`quiet.sh`](#is-the-machine-quiet) |

## Before timing anything

### Is the machine quiet

    scripts/ab/quiet.sh

The load, every process above 5% of a core in top's current frame (`ps` %CPU is a lifetime
average), and the running `systemd-run` jobs; exit 1 when a process uses more than half a core. Run
it before and after a timed run and keep both outputs with the numbers.

### Environment variables

| variable | what it does |
|---|---|
| `AB_BUILD` | the build directory. Put it on disk, not on `/tmp`, which is tmpfs. |
| `AB_CORE` | the core the measured process is pinned to |
| `NANOBENCH_INCLUDE` | the directory holding `third-party/nanobench.h`; default `test/`, the vendored copy |
| `AB_EXTRA_FLAGS` | `run.sh`: appended to the compile line of both sides; `realloc_vector.sh`: to every compile, e.g. `-stdlib=libc++` |

**`AB_BUILD`.** These scripts stop when it is unset: `clear_sparse.sh`, `drift_variants.sh`,
`erase_bulk.sh`, `find_segmented.sh`, `index_load.sh`, `load_factor.sh`, `mapped_view.sh`,
`probe_sequence.sh` (`time` and `score`), `realloc_vector.sh`, `redpanda_lb.sh`,
`segment_size.sh`, `small_hits.sh`, `small_maps.sh`, `teardown_order.sh` and
`try_emplace_hit.sh`. Every other script falls back to `mktemp -d`, which lands on `/tmp`.
`shape_search/run.sh` uses `SS` instead.

**`AB_CORE`.** The scripts do not agree on what an unset `AB_CORE` means:

| unset `AB_CORE` | scripts |
|---|---|
| pins to core 2 | `caller_corpus.sh`, `clear_sparse.sh`, `drift_variants.sh`, `find_segmented.sh`, `hash_others.sh`, `load_factor.sh`, `redpanda_lb.sh`, `shape_search/run.sh`, `small_hits.sh`, `small_maps.sh`, `teardown_order.sh`, `try_emplace_hit.sh` |
| pins nothing | `back_pointer.sh`, `bench_readme.sh`, `erase_bulk.sh`, `huge_pages.sh`, `index_load.sh`, `mapped_view.sh`, `maps_one.sh`, `perwl.sh`, `place_inline.sh`, `prefetch_index.sh`, `prefetch_lines.sh`, `probe_sequence.sh`, `realloc_vector.sh`, `rehash_size.sh`, `same_binary.sh`, `segment_size.sh`, `value_prefetch.sh` |
| not read | `alloc_timeline.sh`, `maps.sh`, `move_home.sh`, `probe_length.sh`, `run.sh`, `solo.sh`, `window.sh`; `regen.sh` takes `-o CORE` (default 2) |

So set it every time, and to the same core.

**`NANOBENCH_INCLUDE`** is read by `maps.sh`, `maps_one.sh`, `hash_others.sh`, `bench_readme.sh`
and `regen.sh`. `run.sh`'s header names it too, but the script always builds against the vendored
copy. `maps.sh` and `regen.sh` refuse a nanobench without `targetIntervalWidth()`
(martinus/nanobench#189). The vendored copy has it, so this only matters if `NANOBENCH_INCLUDE`
points somewhere older.

**`AB_EXTRA_FLAGS`** is how a `run.sh` run turns a compile-time switch off for baseline and
candidate together:

    AB_EXTRA_FLAGS='-DANKERL_UNORDERED_DENSE_HAS_SSE2=0 -DUDMBASE_UNORDERED_DENSE_HAS_SSE2=0'

Both prefixes are needed: the baseline header is rewritten into its own macro namespace, so
defining only one of them would compare a scalar candidate against a vector baseline.

The include paths of the other maps (`ABSL_ROOT`, `FOLLY_ROOT`, ...) are under [`maps.sh`](#mapssh).

### Which way each ratio points

Check the line before quoting a number. The harnesses use both directions.

| harness | prints | faster is |
|---|---|---|
| `run.sh` | `base/cand`, time | above 1.00 |
| `solo.sh` | baseline/candidate, the score | above 1.00 |
| `same_binary.sh` | plain/with the setting, the score | above 1.00 |
| `perwl.sh` | candidate/baseline, `ins/op` by default | below 1.00 |
| `back_pointer.sh` | patched/base, ns per operation | below 1.00 |
| `churn_rounds.sh` | candidate/base, ns and instructions per churn round | below 1.00 |
| `rehash_size.sh` | plain/pipelined | above 1.00 means the pipeline wins |
| `drift_variants.sh` | base/variant | above 1.00 |
| `erase_bulk.sh` | current/prototype | above 1.00 means the prototype wins |
| `prefetch_index.sh`, `probe_sequence.sh time` | shipped/variant | above 1.00 means the variant wins |
| `place_inline.sh` | without/with the attribute | above 1.00 means the attribute wins |

### Measurement rules

Every rule here is here because breaking it produced a wrong answer.

1. **Interleave the alternatives, paired in one process.** nanobench's `compare()` runs them
   interleaved round after round, so a clock ramp or a noisy neighbour hits all of them equally and
   cancels out of the ratio. The first two versions of `sweep.cpp` measured main to completion,
   then this map, then boost, and their numbers were not reproducible: two runs of identical work
   disagreed by up to 140%, and one contaminated run put a whole octave 70% high while looking
   perfectly smooth. The one exception is a change to inlining, which the paired harness gets
   wrong: use [`solo.sh`](#solosh-perwlsh-and-same_binarysh).
2. **Report an octave of sizes, never one size.** See [Why an octave of sizes](#why-an-octave-of-sizes-and-not-one-size).
   A chart of the size axis samples twenty-four points per octave (sixteen for strings), because a
   sawtooth sampled once per octave is a straight line.
3. **Never re-seed the workload's rng inside the timed region**, and shuffle per repetition. A
   replayed key sequence is learned by the branch predictor: see
   [The sweep replayed its key sequence](#the-sweep-replayed-its-key-sequence-2026-09-06).
4. **Rebuild the maps at each sample point rather than grow them through the points.** See
   [Pairing does not make one run right point by point](#pairing-does-not-make-one-run-right-point-by-point-2026-09).
5. **Read a 50% hit rate beside all hits and all misses, never alone.** It can rank two maps the
   opposite way from both of its parts: see
   [A 50% hit rate](#a-50-hit-rate-ranks-maps-differently-from-both-its-parts-2026-09-06).
6. **Say whether a lookup number is throughput or latency.** See [`latency.cpp`](#latencycpp-throughput-is-not-latency).
7. **A million entries is not past the cache here.** This machine has 64 MB of L3 in two 32 MB
   slices and `AB_CORE` pins to one core, so a million entries of `map<uint64_t, uint64_t>` is
   26 MB here and 32 MB in boost, both inside it. Two million is the first size that is clearly out.
8. **Check anything surprising against a one-map-per-binary run under `perf`** ([`maps_one.sh`](#maps_onesh)).

## Header against header

### `run.sh`, paired in one process

    scripts/ab/run.sh [-r REV] [-b] [-c COMPILER] [-p POINTS] <workload|all> [epochs]

Builds the working-tree header against `REV`'s (default `HEAD`) in one binary - the baseline is
renamed into a second namespace - and runs nanobench's `compare()` on them, interleaved (rule 1
above). `-b` adds `boost::unordered_flat_map` (needs its headers). `epochs` defaults to 12. The
workloads are `test/bench/workloads.h`, the ones `bench_quick_overall_udm` scores - including
`churn64`/`churnstr`, a table that grows once and then only erases and inserts, and the `*big`
five, a `map<uint64_t, big_value>` whose 64 byte mapped value is what separates a dense map from a
flat one - plus all-hits and no-hits lookups. Its string keys run from 8 to 135 bytes, skewed
towards short; a fixed length would leave the length dispatch of the hash perfectly predicted.

Each line prints `base/cand` and its interval as `[lo .. hi]`. The ratio is the baseline's median
over the candidate's, so **above 1 the working tree is faster**. Believe a change when the interval
excludes 1.000. With `-b` the line also prints `boost/cand`.

`AB_BUILD` keeps the binaries (default: a temporary directory), and `AB_EXTRA_FLAGS` reaches both
sides (see [Environment variables](#environment-variables)). The tree is not touched.

    scripts/ab/run.sh -b all 12 | tee run.txt && scripts/ab/summarize.py run.txt

`summarize.py` turns one run's `#ratio` lines (the octave geomean per workload) into a markdown
table. Every column is the other map's time over the candidate's, so above 1.00 always means the
working tree is faster. It still reads logs from before 2026-09-07, which have one size per
workload, and says which kind it read; the two are not comparable.

### Why an octave of sizes and not one size

**Every size-sensitive workload is measured at five sizes across one octave and what is reported is
the geometric mean of those five ratios** (`-p` changes the count; `-p 1` is the single size the
score used before 2026-09-07 and runs five times faster). This is not a refinement. A table doubles
its bucket array at one size and not at another, so its load factor sweeps a sawtooth from about a
half up to the maximum and drops back, and the cost of every lookup, insert and erase rides it. Two
indexes that hold different numbers of slots per group double at *different* sizes, so a comparison
at one fixed size reports wherever that size happens to fall on each of their sawtooths.

Measured, an eleven-slot group against the shipped sixteen-slot one:

| | one size, n=200000 | octave geomean |
|---|---|---|
| `rmiss64` | 1.384 | 1.039 |
| `churn64` | 1.199 | **0.974** |
| `build64` | 0.924 | 0.992 |

Churn reversed sign, and every headline number of that run sat inside the sawtooth's own range,
which spans 0.79 to 1.33 point to point. The same thing happens to the boost column even with the
header untouched: a single same-code run reads `boost/cand` at 1.205, 0.641, 0.649, 0.685 and 0.831
across one octave of `churn64`, a 1.9x swing, geomean 0.779.

### Fifty points draw it, five average it out

`-p 50` measures fifty sizes across the octave instead of five, and what it draws is not what five
points suggest. The top of the cycle is a *point*: a sweep spaced a fifth of an octave apart gets
no nearer the peak than load 0.763, one spaced a fiftieth reaches 0.795 of a maximum of 0.800, and
the amplitude it then reports is far bigger.

| dearest over cheapest, per element across the octave | 5 points | 50 points |
|---|---|---|
| `rmiss64` | 1.286x | **1.458x** |
| `churn64` | 1.142x | **1.284x** |
| `churnbig` | 1.148x | 1.247x |
| `rhit64` | 1.115x | 1.168x |
| `churnstr` | 1.055x | 1.120x |
| `rmissstr` | 1.061x | 1.099x |

Each point line carries the load factor of a table of that size, so where on the cycle a number
sits is readable rather than inferred, and each workload prints its cheapest and dearest point;
where the workload's live size is about half of n (`ie*`, `find*`) the load is left off rather than
guessed.

**What that is worth depends on whether the two maps double at the same sizes.** Taking the fifty
points of a run apart into the ten five-point sweeps inside it - every tenth point, each one
spanning the whole octave, each one a sweep this harness would have been happy to report - and
comparing each to the fifty-point geomean:

| | `base/cand`, the same header both sides | `boost/cand` |
|---|---|---|
| `churn64` | 0.999 .. 1.005 | **0.742 .. 1.023** |
| `churnbig` | 0.995 .. 1.002 | 0.787 .. 1.069 |
| `churnstr` | 0.998 .. 1.001 | 0.855 .. 1.038 |
| `rmiss64` | 0.989 .. 0.996 | 0.833 .. 1.010 |
| `build64` | 0.992 .. 1.003 | 1.459 .. 1.571 |
| `rhit64` | 0.974 .. 0.980 | 0.753 .. 0.776 |

Against another revision of this header the five-point sweep is worth 0.6% - the two sawtooths are
in phase, so they cancel out of the ratio whatever is sampled, which is why every same-family
paired number in this project is sound however it was taken. Against boost, whose bucket counts are
a different sequence, the same five points land anywhere within **26%** of the answer: `churn64`
reads 0.742 or 1.023 for one quantity depending only on where the five sizes start. Both fifty-point
runs made on the day agree to 0.4% on that spread, so it is phase and not noise. **A cross-family
ratio wants fifty points; a header-against-header one does not.**

The cycle is one octave long only because the array doubles, which is the map's policy and not a
law. So the harness measures it: before anything is timed it inserts into each map under comparison,
records every size at which `bucket_count()` changes, prints those sizes and the ratio between them,
and says whether an octave is one whole turn. A growth factor under two - which this project's
notes list as a knob - would make the geomean over an octave weigh part of the cycle twice, and the
run now says so where it cannot be missed instead of being quietly wrong.

Fifty points do not make the run ten times longer, because what a point costs was cut where the
sawtooth needs the points and left alone where it does not. All twenty workloads, twelve epochs,
clang on a 7950X: **2m21 at five points and 5m34 at fifty**, where the five-point run cost 3m19
before this change. With `-b`, three alternatives instead of two: 4m51 before, 3m32 and 8m37 now.

| workload | sizes at `-p 50` | why |
|---|---|---|
| `it*`, `hashstr` | 1 | no bucket array whose load factor cycles, and iteration is quadratic in the element count |
| `ie*`, `find*` | 5 | the map grows from empty through every doubling while the workload runs, so the cost is already an integral over the cycle: measured over one octave, `ie64`'s per-element cost moves 1.03x and `find64`'s a monotone 1.10x, neither with a cycle in it |
| `build*`, `churn*` | 50 | n is the live size and the payload is n operations; both carry the whole sawtooth |
| `rhit*`, `rmiss*` | 50 | the sharpest sawtooth there is here (1.32x on a miss), and a point costs the same at every size |

The two lookup workloads pay for the other fifty: they search a table built **outside** the timed
region, a million times rather than ten, which is what makes a point of the sweep cheap without the
fill being part of the ratio. Their absolute times before and after 2026-09-12 are not comparable,
**and neither are their ratios against a map that is not this header**: `rhit64` against boost read
0.798 with the fill inside the timed region and 0.760 without it, `rmissstr` 0.931 and 0.832. Their
ratios against another revision of this header are unchanged to within 1%, because there both sides
pay the same fill and it cancels. Nothing scored changed.

`it64`, `itstr`, `itbig` and `hashstr` are measured at one size on purpose. Iteration walks the
dense value vector, which has no buckets and so no sawtooth to average out, and its cost is
quadratic in the element count, so sweeping it would triple the run for an answer that does not
move; `hashstr` never touches a table. The sizes are template parameters rather than function
arguments, so the default instantiation is the same code `bench_quick_overall_udm` has always
compiled - turning a literal loop bound into a runtime value would be a change to the scored
benchmark even at the same value, and its absolute numbers are only comparable across time if its
workloads do not move. That is also why the point count is a compile-time constant: `-p` rebuilds
the binary rather than re-running it, which costs 17 seconds of clang at fifty points against four
at five.

### `solo.sh`, `perwl.sh` and `same_binary.sh`

    AB_BUILD=/home/martinus/gra/x scripts/ab/solo.sh [-r REV] [-c COMPILER] [-t TESTCASE] [-h HEADER] [rounds]
    scripts/ab/perwl.sh [-m ins|ns|cyc|bra|miss] [-t TESTCASE] <AB_BUILD dir>
    scripts/ab/same_binary.sh [-t TESTCASE] [-b BINARY] [rounds] VAR=value [VAR=value...]

`solo.sh` builds the scored benchmark twice, from two copies of the source that differ only in the
header (`REV`'s, default `HEAD`, against the working tree's or `-h HEADER`), and alternates whole
runs, 3 rounds by default. Use it for anything that touches an `always_inline`, a function's size
or a template's instantiation boundary. The paired harness compiles both headers into one
translation unit, which is where a compiler runs out of inlining budget. Removing
`do_place_element`'s force-inline read 0.979 there under clang and 0.995 under gcc, where
`solo.sh` reads 1.017 and 1.039: a sign reversal on both compilers (2026-09-08). It prints
baseline/candidate per round; above 1.00 the candidate is faster. `-t
bench_quick_overall_udm_bigbucket` runs the same fifteen workloads over `group_big`. It cannot
cancel drift, and the two binaries have different code layouts. It also appends every round to
`$AB_BUILD/rounds.txt` and its geomean line is over the whole file: delete the file or use a fresh
`AB_BUILD` per candidate.

`perwl.sh` reads the two binaries `solo.sh` left in its `AB_BUILD` and prints candidate/baseline per
scored workload. The default column is `ins/op`, which neither code layout nor drift can move: two
runs of the same two binaries give the same fifteen numbers to four decimals. A difference is the
change or the inliner, never noise, and a workload that *cannot* run the changed code and still
moves is the inliner (#254, #268). Below 1.00 the candidate does less. `-m ns` is time per
workload. This is the measurement that decides anything under 10%.

`same_binary.sh` runs one binary (default `builddir/clang_release/test/udm-test`, 5 rounds)
alternately with and without the environment settings it is given, for what the paired harness
cannot see because both sides share a process: the page size (`GLIBC_TUNABLES=glibc.malloc.hugetlb=1`),
an allocator tunable, a CPU governor. There is no second build and no code layout to argue with.
Above 1.00 the setting is faster.

## Header patches, one variant per binary

These scripts copy the header, apply a patch from this directory to the copy, and build one binary
per variant. The working tree is not touched, and the variants are fixed when the run compiles.

### `back_pointer.sh`: any patch, per operation, across sizes

    AB_CORE=2 AB_BUILD=/home/martinus/gra/x scripts/ab/back_pointer.sh [-c COMPILER] [-r ROUNDS] [sizes...]
    AB_CORE=2 AB_BUILD=/home/martinus/gra/x AB_PATCH=back_slot_hint.patch AB_SWITCH=UNUSED AB_KEYS="str u64" scripts/ab/back_pointer.sh [-c g++] [-r 5] [sizes...]

The shape to copy for a change too large to live in a harness file: the experiment is a unified
diff in this directory, the shipped header keeps one configuration, and the script applies the
patch to a copy and renames it into its own namespace so the two variants build as two binaries.
Rounds alternate the two (default 5), and each cell prints the median with the min-max of the
rounds. The default sizes are 50000, 200000, 800000, 2000000 and 4000000.

It was written for the slot back-pointer of #266 (`back_pointer.patch`, ten maintenance sites in
the map): `build`, `churn`, `erasekey`, `eraseiter` and `find` at five sizes for three value
shapes, plus live bytes per entry. `find` is the control, because no variant of that change can
reach it. The answer is in `notes/index-design.md` under "A slot back-pointer, re-tested across the
cache boundary".

`AB_PATCH` takes any patch in `scripts/ab/`. `AB_SWITCH` is the macro's name after
`ANKERL_UNORDERED_DENSE_`, and can be any word for a patch without one. `AB_KEYS` picks the key
types (default `str u64 big`). Measured this way:

- `stored_hash.patch` with `AB_SWITCH=STORED_HASH`: the stored hash per value of #365 ("Storing
  the hash per value").
- `back_slot_hint.patch` (the hint, on only for `detail::key_compare_is_call<Key>`): "A hint for
  `back()`'s slot".
- `rehash_key_prefetch.patch` (a prefetch of a string key's bytes ahead of the rehash ring): "Where
  `hash_bytes` spends its time in the score".

It prints patched/base; below 1.00 the patch is faster. The patch is taken against the working
tree's header, so the working tree must be unpatched. Two key types at the five default sizes take
~25 minutes per compiler.

### `drift_variants.sh`

    AB_BUILD=/home/martinus/gra/x scripts/ab/drift_variants.sh <rounds> [baseline rev, default origin/main]

Times patched copies of the header against a baseline revision, one map per binary, over
`move_home.cpp`'s churn at 52363, 838860 and 3355443 entries (load 0.799 after reserve), with 0 and
1 writing hits per round. `AB_BUILD` is required. It pins to `AB_CORE`, default 2, and `CXX_MH`
picks the compiler (default `clang++`).

- `AB_VARIANTS` names each variant as `name:patch+patch[:cxxflags]`, patches from `scripts/ab/`,
  applied in order. The default is the same-size rebuild of #363 at three triggers
  (`p10`, `p25`, `p50`: `rebuild_same_size.patch` with `-DUDM_DRIFT_PCT=10`, 25, 50). Others:
  `pb:block96.patch+step1_pullback.patch` for #364 (control `b96:block96.patch`), and
  `ex:block96.patch+exact_counter.patch` for #366.
- `AB_MODES` picks `move_home.cpp`'s modes, default `round missmix hitmix`: the churn round alone,
  and a round plus four misses or hits. `miss` and `hit` (lookups only, on the table the churn
  left) run only when named here. They time 3M lookups: n/10 was 40 us at 52363 and was noise.
- `AB_SMOKE=1` runs the smallest size, the first mode and a tenth of a turnover.

It prints medians in ns per round or per lookup and base/variant; above 1.00 the variant is faster.
About six minutes per round for four variants and three modes.

### `rehash_size.sh`: the rehash pipeline against table size

    AB_CORE=2 AB_BUILD=/home/martinus/gra/x scripts/ab/rehash_size.sh [-c COMPILER] [-r ROUNDS] [-k u64|str] [-m rehash|build] [sizes...]

`scripts/ab/rehash_size.sh` puts `fill_buckets_from_values` against the same loop with its ring and
prefetch removed (`scripts/ab/rehash_plain.patch`), one variant per binary, alternated round by
round. It was written to answer whether the pipeline is a loss at the small sizes it had never been
measured at; the answer and the tables are in `notes/index-design.md`, "The rehash pipeline below
200000 entries".

```sh
AB_BUILD=/home/martinus/gra/x AB_CORE=2 scripts/ab/rehash_size.sh -r 49 -k u64   # the loop alone
AB_BUILD=/home/martinus/gra/x AB_CORE=2 scripts/ab/rehash_size.sh -r 25 -k str -m build
AB_BUILD=/home/martinus/gra/x AB_CORE=2 scripts/ab/rehash_size.sh -c g++ -r 49 -k u64 22627
```

Two modes, and they do not agree, which is the point of having both. `-m rehash` times `rehash(0)`
on a map that is already at the bucket count `rehash(0)` asks for, so the header skips the
allocation and runs `clear_buckets()` plus the loop: that isolates the loop and reads a 4.4% loss
for an integer key at 122 KB of index. `-m build` builds from empty, which is where the loop runs
for a caller, and there the same cell is 0.974 under gcc and 1.023 under clang. Quote which one a
number is. Both print `plain/pipelined`, so above 1 the pipeline is winning, and both print the
spread of each cell's rounds beside it - a cell whose spread is the size of the difference has not
measured the difference.

**Each mode gets its own binary, and that is load-bearing for the numbers rather than for tidiness.**
With both timed functions in one translation unit the second one changed the first: the pipelined
side of `-m rehash` read 1.45 ns per element before `measure_build` was added to the file and 1.62
after, with the plain side unmoved, which turned a 4% dip into 13%. The binaries are deterministic,
so that was the inliner. `-DREHASH_MODE_BUILD` splits them, and `-DREHASH_REPS=N` - which the perf
recipe below uses - is an `#if` and not a runtime switch so that the default translation unit stays
byte-identical to the one the tables were taken with.

A whole sweep is 12 seconds, so rounds are cheap here: the same 49-round sweep run twice agrees on
every cell to 1.5%, which is what said the dip in the middle of the integer column is a shape rather
than a noisy cell.

```sh
# instructions and cycles per element, equal work on both sides
clang++ -O3 -DNDEBUG -std=c++17 -DREHASH_REPS=110 -Iinclude -Itest scripts/ab/rehash_size.cpp -o pf
taskset -c 2 perf stat -e cycles,instructions ./pf u64 rehash 22627   # "elements N" on stderr
```

### `erase_bulk.sh`: `erase_if` and `erase(first, last)` (#388)

    AB_CORE=2 AB_BUILD=/home/martinus/gra/x scripts/ab/erase_bulk.sh [-c g++] [-r 5] [check|if|range ...]

`erase_bulk.patch` applied to a copy of the header, so the working tree's header stays unpatched.
The patch adds `erase_if_proto<Mode>` and `erase_range_proto<Mode>`: mode 0 erases one by one (for
`erase_if` with the lookahead over the known targets), mode 1 compacts the values and rebuilds the
index once, -1 picks by the gate `erased * ANKERL_UD_ERASE_FACTOR >= survivors` (8 by default;
`AB_DEFS="-DANKERL_UD_ERASE_FACTOR=4"` moves it, `ANKERL_UD_ERASE_AHEAD` the lookahead). `if` and
`range` are one binary each (`erase_if.cpp`, `erase_range.cpp`) with the variants as template
parameters and their rounds alternating: 5 sizes from 1000 to 4M, 12 erased shares from 0.1% to
95%, `uint64_t` and `std::string` keys, the range at the back and at the front. Every cell times
about two million elements over copies of one master map, made and destroyed outside the clock.
Prints ns per element of the map before the erase and current/prototype, above 1.00 is the
prototype faster. `check` (`erase_bulk_check.cpp`, ASan+UBSan, `_GLIBCXX_ASSERTIONS`) compares the
prototypes with the shipped functions on random maps. `-r 1` smokes every cell in ~2 minutes per
benchmark; `-r 5` is ~15 minutes per benchmark and compiler. `erase_if <0|1|2> <n> <share>` on the
binary runs one variant alone for `perf` (0 current, 1 one by one, 2 rebuild). The numbers are in
`notes/index-design.md`, "`erase_if` and range erase one element at a time".

### `load_factor.sh`: the default maximum load factor, swept

    AB_BUILD=/home/martinus/gra/x scripts/ab/load_factor.sh [-r REV] COMPILER [values...]

`scripts/ab/load_factor.sh` makes each value the working tree header's `default_max_load_factor` in
turn and runs `run.sh -r REV -p 50 all 12` against it, pinned to `AB_CORE` (default 2); the first
value is the same-header control. It edits the header between runs and restores it on exit, and
refuses to start on a header with local changes. Written for #306; the results are in
`notes/index-design.md`, "The default maximum load factor swept".

```sh
AB_BUILD=/home/martinus/gra/x scripts/ab/load_factor.sh clang++ | tee clang.txt   # 0.8 0.75 0.85 0.875 0.9, 28 minutes
AB_BUILD=/home/martinus/gra/x scripts/ab/load_factor.sh g++ 0.8 0.875
```

### `prefetch_index.sh` and `place_inline.sh`

    AB_BUILD=/home/martinus/gra/x AB_CORE=2 scripts/ab/prefetch_index.sh [rounds] [sizes...]
    AB_BUILD=/home/martinus/gra/x AB_CORE=2 scripts/ab/place_inline.sh [rounds] [sizes...]

Two one-header-per-binary harnesses from the 2026-10-02 cross-read of the notes, both patching
copies of the working tree's header so the tree is untouched, both compilers, rounds rotated,
medians. `scripts/ab/prefetch_index.sh` times the scored benchmark's `find_all` with both of
`prefetch_index`'s lines, with only `p + 87` and with only `p + 64`, from 50000 to 16M entries.
`scripts/ab/place_inline.sh` builds a map from empty in a translation unit holding nothing else,
with `place_element_at`'s `always_inline` and without, and reads `perf stat` instructions too. The
results are in `notes/index-design.md`, "`prefetch_index`'s two lines re-measured" and
"`always_inline` on `place_element_at` re-measured".

```sh
AB_BUILD=/home/martinus/gra/x AB_CORE=2 scripts/ab/prefetch_index.sh 5    # about an hour
AB_BUILD=/home/martinus/gra/x AB_CORE=2 scripts/ab/place_inline.sh 5      # about ten minutes
```

### `probe_sequence.py` and `probe_sequence.sh` (#355)

`scripts/ab/probe_sequence.py` writes a copy of the working tree's header that walks another
probe sequence; every walk then goes through one `advance()`, and `--check` proves that each
variant visits every group within its bound. `--list` names the variants, and the docstring says
what each one asks. `scripts/ab/probe_sequence.sh` runs them: `probes` (groups per lookup through
`probe_length.sh`, which takes `AB_HEADER` and a group count for this), `score` (`solo.sh -h`,
which takes the candidate header from a file, then `perwl.sh`), and `time` (a churned table, fresh
lookups and builds, one binary per variant, `AB_CXX` for one compiler, `AB_SMOKE=1` for the
smallest size of each). The result is in `notes/index-design.md`, "Seven probe sequences".

```sh
scripts/ab/probe_sequence.py --check
scripts/ab/probe_sequence.sh probes tri dh dhcls                                   # minutes
AB_BUILD=/home/martinus/gra/x AB_CORE=2 scripts/ab/probe_sequence.sh score 5 dh    # ~20 min per variant
AB_BUILD=/home/martinus/gra/x AB_CORE=2 AB_CXX=g++ scripts/ab/probe_sequence.sh time 5 dh
```

### `teardown_order.sh`

    AB_BUILD=/home/martinus/gra/x scripts/ab/teardown_order.sh [-r REV] [-c COMPILER] [PASSES [ROUNDS [SIZES...]]]

`scripts/ab/teardown_order.sh` builds a `segmented_map` from empty, destroys it and builds it again,
for main's header, the working tree's, and the working tree's with
`scripts/ab/teardown_blocks_forward.patch`; what it prints is described at the top of
`scripts/ab/teardown_order.cpp`. One process per size, so every first build is on a fresh heap,
pinned to `AB_CORE` (default 2). The results are in `notes/index-design.md`, "Tearing a
segmented_map down in reverse".

```sh
AB_BUILD=/home/martinus/gra/x scripts/ab/teardown_order.sh -c clang++           # 3 passes, 7 rounds, 50000 200000 1000000
AB_BUILD=/home/martinus/gra/x scripts/ab/teardown_order.sh -c g++ -r HEAD~1 1 3 50000
```

### `churn_rounds.sh`: the score's churn alone, several trees

    AB_BUILD=/home/martinus/gra/x cputune run -c 2 -- scripts/ab/churn_rounds.sh [-c g++] [-r 5] [-b] <base tree> <candidate tree>...

Builds `churn_rounds.cpp` once per source tree (any directory with `include/ankerl/unordered_dense.h`:
a `git archive` of main, a worktree, a copy with a patch applied) and alternates the binaries round by
round. It runs `workloads::churn` for the three scored key types at 50000 entries, and with `-b` also
at 800000, and prints per churn round (one erase, one insert, two finds, the fill included) the base's
median ns and instructions and each candidate's ratio to them. A whole run is about 13 s per binary
and round with `-b`. The instruction ratio is deterministic; at equal instructions a time ratio within
1-2% is layout. Results: `notes/index-design.md`, "The back slot hint and an in-place backfill".

### `move_home.sh` and `window.sh`

    scripts/ab/move_home.sh <miss|hit|round|missmix|hitmix> <entries> <turnovers> <writing hits per round> <reps>
    scripts/ab/window.sh [-k u64|str] <check|build|hit|miss|churn|memory> <entries> <reps>

`move_home.sh` builds `move_home.cpp` twice, with `move_home()` on and turned into a no-op, and
runs both: one map per binary, because this is a 10% question about a path the score does not run.
It churns the table `turnovers` times with that many writing hits per round, then times the mode.
**0 writing hits is the control**: `move_home()` never fires there, so whatever the two binaries
differ by is code layout and has to be subtracted. `CXX_MH` picks the compiler.

`window.sh` builds `window.cpp` twice, aligned groups of sixteen (`VARIANT=0`) against a sliding
window of sixteen starting at the home slot (`VARIANT=1`, what `indivi::flat_wmap` does), and runs
one workload on each. The two share everything else: value vector, hash, fingerprints, load factor,
tombstone policy, growth and erase. `check` runs each against `std::unordered_map` over a mixed
stream of operations. The result is in
`notes/index-design.md`, "The sliding window, built and measured rather than simulated".

## Against other maps

### `maps.sh`

    scripts/ab/maps.sh [-c COMPILER] [-s] [-r REV] <check|speed|memory|names> [u64|str|big] [base]

`run.sh` compares this header against another revision of itself. `maps.sh` compares it against
everything else: `boost::unordered_flat_map` and `unordered_node_map`, `absl::flat_hash_map` and
`node_hash_map`, `folly::F14ValueMap`/`F14VectorMap`/`F14NodeMap`, `emhash8::HashMap`,
`emilib::HashMap`, `indivi::flat_umap` and `flat_wmap`, Verstable, ihtab, `std::unordered_map`, and
this header at `-r REV` (default `v4.11.0`) - eighteen maps for an integer key, sixteen for a
string, all in one process with `compare()` interleaving them. Every map gets this library's hash.
`boost` and `absl` appear twice, once with their own hash as the control (see
[Whose hash](#whose-hash)).

Every map that is found on the machine is compiled in and one that is not is left out with a note.
The include paths come from the environment (`ABSL_ROOT`, `FOLLY_ROOT`, `FOLLY_CONFIG`,
`EMHASH_INCLUDE`, `INDIVI_INCLUDE`, `VERSTABLE_INCLUDE`, `IHTAB_INCLUDE`, `NANOBENCH_INCLUDE`) and
are documented at the top of the script. F14 needs C++20, so the whole harness is built as C++20 -
the harness's dialect, not the library's.

`check` runs every adapter against this map operation for operation over 400000 mixed operations,
and nothing it measures means anything until that is green; `-s` runs the same thing under ASan and
UBSan, minus abseil, whose installed library half is not built with a sanitizer and whose headers
turn on generation-counter debugging when one is present. `check` is what caught Verstable's
`vt_insert` being `insert_or_assign` where the honest counterpart of `try_emplace` is
`vt_get_or_insert`.

`speed` sweeps three octaves (1000, 32000 and 500000 entries) at five sizes each and reports the
geometric mean per workload ([why](#why-an-octave-of-sizes-and-not-one-size)). `UDM_POINTS` changes
the count - two dozen draws the sawtooth itself rather than averaging it out - and `UDM_INTERVAL`
(default 0.03), `UDM_EPOCHS` (default 200) and `UDM_CSV` do what they say. `big` is the integer key
again with a 64 byte mapped value, which is the axis that separates a flat map from a dense one and
the one an eight byte value hides completely.

`memory` reports peak resident set through `max_rss.h` and peak bytes requested through
`count_alloc.h`, in a binary of its own (`maps_mem`). The counting binary is separate because
interposing malloc costs a node map 4.4% of a build and this map 0.0%, so it must never be linked
into a binary that measures time. `names` prints the map list in order.

### Whose hash

`maps.sh` hands every map this library's hash, because that is the right way to compare
*indexes*. It is not what a caller gets by typing the type name, and that difference is large
enough to change answers. So `boost-own` and `absl-own` are the same maps with the hash they ship
with, as a control, and the size charts draw boost with its own hash as a dashed fifth line.

**It has already changed an answer.** For `uint64_t` keys boost's own hash is 1-7% faster than this
wyhash - `boost::hash<uint64_t>` is near the identity, foa mixes internally, and the multiply is
pure cost - and for `std::string` keys it is 8-31% slower (31% on a hit). That reverses the string
lookup ranking: this map is 1.07-1.17x *behind* boost given this wyhash and 0.82-0.96x *ahead* of
boost with the hash it ships with. Every "boost wins string lookups" in these files was a statement
about boost holding this project's hash, and now the charts say both.

[`bench_readme.sh`](#bench_readmesh) answers the other question outright: every map with its own
hash and its own defaults.

### `maps_one.sh`

    AB_BUILD=/home/martinus/gra/x scripts/ab/maps_one.sh [-c COMPILER] [-k u64|str|big] <workload> <entries> <reps> [map...]

`maps_one.sh` builds **one map per binary** and runs it under `perf stat`, because a binary holding
several maps has a code layout that moves by more than a 3% question every time any of them
changes. Anything under about 10% is decided there, with counters, and not by the paired harness.
With no map named it does all of them; the `none` workload nets out the loop.

All three arguments are required, so the binary's own default of 30000000 operations never applies.
`reps` is a count of operations; a small number measures the machine's noise floor rather than the
map. **Run `maps.sh` first with the same `AB_BUILD` and compiler**: this script takes the map names
from `$AB_BUILD/maps`, 4.11.0 from `$AB_BUILD/base411.h` and nanobench's object file from there.
`AB_CORE` pins the measured binary to one core, which the cycle columns want and the instruction
counts do not need; unset, nothing is pinned.

Two of its workloads are the insert path taken apart, because that is where this map is furthest
behind a flat one and nothing measured it on its own. `insert` builds a map that was told its size
first, so growth and the rehash are out of it and what is left is a probe that misses, a value
appended and a slot pointed at it; `bump` is `++m[k]` on a key that is already there, which places
nothing and is the commonest map operation there is. Both count `reps` in operations, so every
column is per insert and per bump, and both put their round in a `noinline` function so that
`objdump -d` has a symbol - which is the whole point of them, since the question is which
instructions are in it.

### `bench_readme.sh`

    AB_CORE=2 AB_BUILD=/home/martinus/gra/x scripts/ab/bench_readme.sh [-c COMPILER] [-b BASE] [-r ROUNDS] [-o OUTDIR] [-w WORKLOAD,...] [-u REV] [map...]

`bench_readme.sh` measures every map in the configuration a caller gets by typing its type name,
own hash included, which is what the README's graphs are about. It builds one binary per map rather
than one process holding them all, sweeps five sizes across an octave from `-b` (default a million
entries) at ten million operations a cell, three rounds by default, and writes
`OUTDIR/bench_readme.csv` (default `doc/`) plus four SVGs: per key type, one chart of this map and
4.11.0 against the other libraries, and one of the shapes this map can be asked to take.

Seven workloads, five of them drawn: `buildfree` (construct, fill and destroy), `find` (50% hits),
`churn`, `iterate` and `rss` (peak resident set). `build` (inserts only) and `memory` (bytes
requested, from interposed allocators) are measured beside them as the controls that `buildfree`
and `rss` were chosen against. The two counted workloads, `rss` and `memory`, run in the first
round only: one build settles them to the page and repeats come back byte-identical.

`-u REV` builds every row of this map from `REV`'s headers instead of the working tree's, so the
README can show a release (`-u v5.2.0`); the harness itself stays the working tree's. `-w` re-takes
some workloads and updates only those rows of the CSV; `-w memory` re-takes one panel in about five
minutes. Only do that within one sitting. A full run took 1h45m when this was first written and
about 2h45m with today's 25 maps. `AB_CORE` pins only when set.

It compiles with `-DUDM_DEFAULT_HASH -DUDM_VARIANTS`, which is what switches `maps.h` from one
shared hash to each library's own and adds this map's opt-in shapes (segmented, big buckets, pmr,
huge pages) to the list. So its binaries are *not* interchangeable with `maps.sh`'s, and it writes
them under their own names inside `AB_BUILD` (`maps_readme`, `one_*`, `mem_*`).

### `hash_others.sh`

    scripts/ab/hash_others.sh [-c compiler] [-r baseline-revision] [-n runs] [table|sweep] [interval-width]

The same idea for the *hash* rather than the index: every string hash in one process, reporting
**latency and throughput separately** because they order the candidates differently - a map pays
latency, since the hash's result is the address of the group to probe. `table` (the default) is six
key lengths and the scored suite's own mix; `sweep` walks 4 to 1024 bytes for the latency chart
(`mapsplot.py hashlat`). The interval width defaults to 0.02. `-n` runs the whole thing in that
many fresh processes and prints the median of each point, with the worst spread on stderr.

The hashes: this library's wyhash, its older version from `-r` (default `v4.11.0`), `boost::hash`,
`absl::Hash`, `folly::hasher` (SpookyHashV2), rapidhash, komihash, polymur and AquaHash, each left
out with a note when it is not found (`ABSL_ROOT`, `FOLLY_ROOT`, `FOLLY_CONFIG`,
`RAPIDHASH_INCLUDE`, `KOMIHASH_INCLUDE`, `POLYMUR_INCLUDE`, `AQUAHASH_INCLUDE`), plus foldhash,
foldhash-q and gxhash, which are ported to C++ in `hash_ports.h` and always built. The ports are
checked against the Rust crates bit for bit. AquaHash and gxhash need AES-NI, so everything is built
with `-maes`, and the other rows read the same with and without it. It pins to `AB_CORE`, default 2.

The chain is built by writing a byte of each answer into the *next key*, not by choosing the next
key with it: choosing puts the key's length and address on the chain, which a real lookup does not
have, and a harness that did read a 1.40x for a change worth nothing. A row that hashes nothing
(`size ^ first byte`) measures what the chain itself costs, ~1.5 ns, which is in every number and
is not part of anybody's hash.

### `data/`

[`data/`](data/README.md) holds the CSVs behind the blog post on index structures - `maps.sh speed`
and `maps.sh memory`, five and three runs merged with `mapsplot.py merge`, and `hash_others.sh`'s
two tables - so its charts can be redrawn without the four hours of measurement or the other maps
checked out.

## Mechanism and counters

### `try_emplace_hit.sh`

    AB_BUILD=/home/martinus/gra/x AB_CORE=2 scripts/ab/try_emplace_hit.sh [-r REV] [rounds]

`scripts/ab/try_emplace_hit.sh` builds `scripts/ab/try_emplace_hit.cpp` against main's header and
the working tree's, both compilers, one map and one mode per binary (`HIT`: `try_emplace` on a
present key; `MISS`: fresh keys into reserved tables; integer or string key), and prints
instructions and cycles per operation read with `perf_event_open` around the timed loop only. Main
against itself reads identical instruction counts, so the counts need no rounds; the cycles do.
Pinned to `AB_CORE`, default 2. Written for #305; the results are in `notes/index-design.md`,
"`try_emplace` on a present key".

```sh
AB_BUILD=/home/martinus/gra/x AB_CORE=2 scripts/ab/try_emplace_hit.sh 3            # working tree against origin/main
AB_BUILD=/home/martinus/gra/x AB_CORE=2 scripts/ab/try_emplace_hit.sh -r HEAD~1 1
```

### `probe_length.sh`

    scripts/ab/probe_length.sh [load] [turnovers] [writing hits per round] [groups, default 4096]

Patches a counter into a copy of the probe and reports **groups visited per lookup**, fresh and
after churn, with an argument for how many writing lookups each churn round does - which is the only
path `move_home()` runs on, so 0 measures the drift and 4 measures what taking it back is worth.
Until 2026-10-02 it, and `scripts/ab/move_home.cpp`, churned in sequential keys (`next++`), which
the hash spreads almost evenly: they read a quarter of the real drift and `move_home` at a tenth of
what it is worth. Both draw random keys now.

Its turnover argument takes ascending checkpoints on one table (`0.1,0.5,1,10`, a few seconds each),
and every checkpoint also prints the mean over the interval since the previous one, sampled every
0.05 turnovers, which is the number to read when something rebuilds the index periodically. It
prints what an exact in-home counter (#366) would make the miss, computed offline from `index()`.
`PROBE_PATCHES=block96.patch+step1_pullback.patch` measures a patch stack from `scripts/ab/` (here
the erase-side pull-back of #364), with `PROBE_CXXFLAGS` for its switches, and counts the rebuilds
and pull-backs of the two patches that have them. `AB_HEADER=<path>` instruments another header
(`probe_sequence.sh` passes each variant this way), and `CXX_PROBE` picks the compiler (default
`clang++`).

### `value_prefetch.sh` (#229)

    scripts/ab/value_prefetch.sh [-c COMPILER] [-k u64|str|big] [-p "14 16 18 20"] [-r REPS]

`scripts/ab/value_prefetch.sh` answers a question about a container this library does not have. A
hit here pays two dependent memory accesses, the group block and then the value, where a flat map
pays one; a container that owned placement could predict the value's address from the group and
fetch both at once. It makes that prediction true inside the shipped map - keys inserted in
home-group order, twelve per group, so the values of group g are twelve contiguous entries - and a
patched `probe()` prefetches them. `-p` lists the sizes as `p`, n = 12 * 2^p entries. It reports
every figure as the **slope of two rep counts** rather than a total, because building a
twelve-million-entry table is most of what `perf stat` sees at that size: measured as totals, a miss
came out at 300 instructions and the fill order appeared to change the cost of a workload that
never reads a value.

### `latency.cpp`: throughput is not latency

`scripts/ab/latency.cpp` answers a question a reader of the index-structures post asked, and the
answer was that they were right. Every lookup harness in this directory draws its next key from an
rng, so several lookups are in flight and what it reports is reciprocal **throughput**. This one runs
the same map both ways: independently, and as a chain where each key is the value the last lookup
returned. At a million entries the chain is 1.3x slower for this map and **3.0x** for
`boost::unordered_flat_map`, because a flat map has one region and one dependent load and so has
more to overlap. The two orderings are not the same: boost takes the independent hit 1.69x faster
and loses the chain, 22.0 ns against 16.6. Throughput is the right thing to measure for a program
that looks up in a loop, and it has to be labelled.

It also fixes a trap worth knowing: the independent loop must do the same work per lookup as the
chain, minus the dependency. Picking the key by reading a shuffled index array adds that array's own
cache misses - 8 MB at a million entries - and then the "independent" loop measures those and comes
out *slower* than the chain.

```sh
clang++ -O3 -DNDEBUG -std=c++20 -Iinclude scripts/ab/latency.cpp -o lat
taskset -c 2 ./lat 1000000 10000000        # both modes, both maps
```

### `find_segmented.sh` (#312)

    AB_BUILD=/home/martinus/gra/x scripts/ab/find_segmented.sh [-r REV] [rounds]

Instructions and cycles per `find()` and `contains()`, `map` against `segmented_map`, hits and
misses, both key types, 50000 and 1M entries, both compilers, one cell per binary. `-r` also builds
`REV`'s header and prints its row first. Pinned to `AB_CORE`, default 2. The result is in
`notes/index-design.md`, "`segmented_map` lookups against `map`, one cell per binary".

### The spill trap and the caller corpus

    clang++ -O2 -std=c++17 -DSPILL -DDIV -DSTORE scripts/ab/spill_trap.cpp -o t && taskset -c 2 ./t
    AB_CORE=2 AB_BUILD=/home/martinus/gra/x scripts/ab/caller_corpus.sh [-c "clang++ g++"] [-n "65536 4194304"] [-r ROUNDS] HEADER...

`spill_trap.cpp` has no map in it. It shows that a spilled loop variable, a 64-bit division and a
store whose address comes from a cache miss, all three together, stop a lookup loop from
overlapping its misses: 48-76 cycles per iteration for any one or two of them, 381 for all three
(#310). `insert_sweep.cpp` is the size axis for `operator[]` and `try_emplace`, one map per binary,
picked with `-DHIT`, `-DBUILD` or `-DCHURN`; its `HIT` and `CHURN` rows fall into that trap unless
built with `-DREADONLY` or `-DPOW2`. The notes call it "stored and reloaded".

`caller_corpus.sh` runs `caller_corpus.cpp`'s nine caller loops, written the way programs write
them, for several headers (a git revision or a path to an `unordered_dense.h`), both compilers, in
cache and past it, one binary per loop, header and compiler. It prints cycles per operation, each
header's ratio to the fastest header in that cell, and each header's **worst ratio**, which is the
number to judge an inlining or insert-shape change by. Instruction counts are deterministic; cycles
are the median of 3 rounds by default. Pinned to `AB_CORE`, default 2. The result is in
`notes/index-design.md`, "The caller corpus".

### `placement.cpp` and `lookup_fills.cpp`

`scripts/ab/placement.cpp` simulates bucketized placement against sliding-window placement with no
map involved, which is how the ungrouped-window idea was priced without building it.

`scripts/ab/lookup_fills.cpp` is a bare lookup loop over `map<int64_t, 8 byte value>` or, with
`-DBOOST_MAP`, boost's, with counters around the loop, for #341: why boost finds faster. Its header
has the build line and the `perf stat` events for where the fills come from.

### `perf` on one workload

`perf stat -e cycles,instructions,branch-misses` on a single-workload runner is what separates
"more instructions" from "more mispredictions"; `perf record -e cycles:pp` for annotate.

## Charts and `doc/`

### `regen.sh`: all of it

`scripts/ab/regen.sh` is the whole pipeline: two renamed baseline headers, four compiled tools
(`sweep`, `valuesize`, `memory`, `hash`), fifteen measurements (eight with `uint64_t` keys including
the hash, seven with `std::string` keys), then `bench_readme.sh` for the README's four charts, about
twenty SVGs and `doc/charts.html`.

```sh
scripts/ab/regen.sh                       # measure everything, then draw    (~10 hours)
scripts/ab/regen.sh --redraw              # draw from the CSVs already there (~2 seconds)
scripts/ab/regen.sh --quick               # measure coarsely, to check the pipeline (~20 minutes)
scripts/ab/regen.sh -r origin/main -j 3234af2 -c g++ -o 3
```

`-r` is the baseline drawn as "robin hood (main)" (default `origin/main`) and `-j` the one drawn as
"4.8.1 (January)" (default `3234af2`). The label "robin hood" is only right for a revision before
the group index landed on 2026-09-05; `v4.11.0` is the last release with it. `-c` picks the
compiler and `-o` the core (default 2).

**`--redraw` is the one to use after changing `plot.py`, `mapsplot.py` or `dashboard.py`**: nothing
is measured, so nothing moves, and a change to how a chart looks can be reviewed against numbers
that did not. It is deterministic - redrawing from unchanged CSVs reproduces every SVG byte for
byte.

A full run has to have the machine to itself. It pins the measurements to one core (`-o`), which
helps and does not make it safe to compile on the others meanwhile. It refuses to start if the
nanobench it can see has no `targetIntervalWidth()`, which only happens when `NANOBENCH_INCLUDE`
points somewhere older than the vendored copy.

### What is tracked under `doc/`

Tracked under `doc/`: `allocated_memory.png` and `allocated_memory.gnuplot`
([`alloc_timeline.sh`](#alloc_timelinesh-memory-against-time)), `bench_readme.csv`,
`bench_readme.ref` and the four `bench-readme-*.svg` ([`bench_readme.sh`](#bench_readmesh); the
top-level README embeds two of them), `index-structure.svg` (`diagrams.py --surface`, shown in
`design.md`), and the documentation pages. Everything
else `regen.sh` writes - the sweep CSVs, the other SVGs and `doc/charts.html` - is derived and not
committed, so a fresh clone does not have it. `plot.py` is driven per chart and `regen.sh` skips one
whose CSV is absent, but `dashboard.py` derives every figure in the page's prose from the CSVs, so
it names what is missing and asks you to run `regen.sh` rather than write a sentence with a hole in
it.

The SVGs stay beside the page and are what a README can embed, because GitHub strips scripts out of
an SVG and will not run any of this in a page.

### `sweep.cpp`: cost against table size

`scripts/ab/sweep.cpp` walks the size axis instead of the workload axis: it grows
`map<uint64_t, size_t>` (or `std::string` keys) through 193 sizes from 16 to a million entries and
times one operation at each, for the working tree, a baseline revision and boost. `scripts/ab/plot.py`
draws the CSV as an SVG with no dependency beyond the standard library. `regen.sh` runs it; by hand:

```sh
clang++ -O3 -DNDEBUG -std=c++17 -DUDM_AB_HAVE_BOOST -I"$build" -Iinclude -Itest \
    scripts/ab/sweep.cpp "$build/nanobench.o" -o sweep     # $build/base.h and nanobench.o as regen.sh leaves them in AB_BUILD
# max 2^20 entries, 24 points per octave, 20000 operations per batch, workload, target interval, key (0 u64, 1 string)
taskset -c 2 ./sweep 20 24 20000 0 0.02 0 > doc/find_vs_size.csv        # 3 = all hits, 4 = all misses
scripts/ab/plot.py doc/find_vs_size.csv doc/find_vs_size.svg \
    "Cost of a random find against table size" "nanoseconds per lookup, 50% of them hits"
scripts/ab/plot.py doc/find_vs_size.csv doc/find_ratio_vs_size.svg \
    "How much faster than robin hood" "times faster than the index this replaces, paired" ratio
```

Pin it to a core (`taskset`) and leave the machine alone: a sweep is 40 minutes and every other
thing the machine does lands somewhere in it.

Add `-DUDM_AB_HAVE_JAN` and a second renamed baseline to put a fourth map on the chart; the
namespace is `udmjan` and the sed is `run.sh`'s with `UDMBASE` swapped for `UDMJAN`:

```sh
git show 3234af2:include/ankerl/unordered_dense.h \
    | sed 's/ankerl::unordered_dense/udmjan::unordered_dense/g; s/ANKERL_UNORDERED_DENSE/UDMJAN_UNORDERED_DENSE/g;
           s/namespace ankerl/namespace udmjan/g' > "$build/base_jan.h"
```

It exists because the scored benchmark stops at 200000 entries, whose index is about a megabyte
and lives in cache on any machine that runs it, and the one structural cost of a dense map - the
value index is a dependent load a flat map does not pay - is invisible there and large once the
index leaves cache.

The default measurement is the scored find workload's: a random lookup with a **50% hit rate**,
decided by an rng of its own rather than alternating, because a predictable sequence of hits and
misses is learned by the branch predictor and stops measuring the branchy part of a probe. The
fourth argument picks the workload: `0` find, `1` churn (an erase and an insert at a fixed size),
`2` insert-and-erase (an `operator[]` and an `erase`, half of each finding nothing), `3` and `4` the
same find with every lookup hitting or every lookup missing, which is what says whether a difference
in `0` is about the lookup or about the unpredictability of its outcome, and `5` the scored churn's
shape with the hit made through `operator[]` - an erase, a writing hit, a miss and an insert - which
is the one workload here that runs `move_home`, since a hit found past its home group moves home
only inside a write. All mutating modes erase before they insert, because the other order crosses
the growth threshold and one operation ends up paying for rehashing the whole table.

Each sample point hands its three batches to nanobench's `compare()` ([rule 1](#measurement-rules)).
The rounds are chosen by asking for a precision - `targetIntervalWidth(0.02)` - rather than by
naming a count, because the count a precision needs depends on the machine. Each row carries
`relative`, `rel_low` and `rel_high`, rendered straight out of the `CompareResult`.

**Every point carries a confidence interval, and the absolute one and the ratio's are not the same
quantity.** The ratio's interval is about a number from which machine drift cancels, because
whatever the machine did during a round it did to all three alternatives. The absolute interval is
about the median epoch of one alternative on its own, so drift does not cancel: it says how tightly
this run pinned its own median, not how well that median would come back on a different afternoon.
Both are nanobench's distribution-free sign test on the paired rounds - the absolute one is
`detail::medianInterval` applied to the per-epoch times, since a `CompareResult` only renders the
ratio's.

Which absolute estimator to plot is decided by that. The *fastest* round is the steadier number
between runs - a machine that drifts slower can only push a measurement up, never below what the
work costs - but there is no distribution-free interval for a minimum, so a band drawn around it
would belong to a different statistic than the line. The charts therefore plot the median with its
band, and the CSV keeps `ns_min` for anyone who wants the floor. Over two runs of the whole sweep on
a quiet machine, how far apart the same point came out, against the width of the band one of those
runs reports for it:

| | median | p90 | worst | interval width |
|---|---|---|---|---|
| absolute, fastest round | **0.49%** | 1.9% | 6.9% | - |
| absolute, median round | 0.78% | 2.6% | 9.3% | 1.5% |
| the paired ratio | 0.92% | 2.9% | 6.0% | 3.3% |

Read the table before reading a band. Typically the band is the *more* conservative of the two: 1.5%
of the median where the median itself moved 0.78% between runs, and 3.3% on the ratio where the ratio
moved 0.92%. What neither band bounds is the tail - a point that came out 9.3% apart is nowhere near
a 1.5% interval - because a within-run interval measures the epochs of one run and says nothing
about what differs between two. That is the whole content of the caption on the chart: it is
precision, not reproducibility, and the two are unrelated at the point where it matters. Both charts
come out of one run: the CSV carries `ns`, `ns_min`, `ns_low`, `ns_high`, `relative`, `rel_low` and
`rel_high` per row.

**The first sample point of the process is measured twice and the first answer thrown away.** It
read high otherwise, and not by a little: at 16 entries boost came out 19% above its own value at 17
entries, in a run whose intervals are 1.5% wide. Cold caches, a cold allocator and a clock still
ramping are all paid by whoever goes first, and pairing cannot cancel it, because what is cold is the
*point* rather than one of the alternatives.

The sweep stops at 1M entries. Above that a single incremental pass is not reproducible whatever the
pairing, because the result depends on page placement of a multi-gigabyte working set that varies
between runs; measuring that regime needs a fresh process per size.

Three more decisions make the picture say something rather than being a smooth line. **Nothing is
reserved**, so each table grows on its own and its load factor rides the sawtooth
([why](#why-an-octave-of-sizes-and-not-one-size)); the dotted verticals are where this map doubles.
**Twenty-four points per octave** (twelve until 2026-09-06), because a sawtooth sampled once per
octave is a straight line. And **two panels**, one to 64K and one over the whole range, with their
own y scales, which is what a detail view is for.

`regen.sh` writes the charts to `doc/` on your machine; they are not committed. The size axis:
`find_hits_vs_size.svg`, `find_vs_size.svg`, `find_ratio_vs_size.svg`, `churn_vs_size.svg`,
`insert_erase_vs_size.svg` and `memory_vs_size.svg`, each but the ratio also as `*_str.svg` for
string keys. The value-size axis: `build_vs_value_size.svg`, `iterate_vs_value_size.svg`,
`memory_vs_value_size.svg` and `memory_vs_value_size_str.svg`. And `hash_vs_length.svg`. What the
sweep measured is under [The size sweep's numbers](#the-size-sweeps-numbers-2026-09).

### Four graphs, if you only get four

Chosen so that each one can change the verdict and no two say the same thing. Every axis here is one
that has flipped an answer in this file's own history. `regen.sh` measures and draws all four (the
commands are in the script).

**1. A find that hits, against table size** (`find_hits_vs_size.svg`). All hits rather than a 50%
mix, because the mix compresses and can invert the order of the maps
([A 50% hit rate](#a-50-hit-rate-ranks-maps-differently-from-both-its-parts-2026-09-06)).
Twenty-four points per octave (sixteen for strings) with nothing reserved, so the load-factor
sawtooth is there; a map read only at powers of two is read at its emptiest. Log x to a million, so
the cache cliff past ~128K is on the picture, which is the largest single effect in any of these
charts.

**2. Churn at a fixed size, against table size** (`churn_vs_size.svg`). The workload that separates
*designs* rather than constant factors, and the one this project had no measurement of until
2026-09-03. Boost swings far more across a single octave here than this map does
([the swing table](#how-far-each-map-swings-across-an-octave)), because overflow bits only ever get
set while counters come back down on every erase. Without it you cannot tell a long-lived table
from a freshly built one, and most tables are long-lived.

**Five series, and one of them is a control.** `this map`, `4.11.0` (the released robin hood index
this one replaces), `4.8.1 (January)` and `boost::unordered_flat_map` are all given *this* map's
hash, so that what differs between them is the index. The fifth, drawn dashed in boost's own colour
because it is the same map, is boost with the hash it ships with - what a caller gets by writing
`boost::unordered_flat_map<K, V>` and passing no third argument. The gap between the two green lines
is what the hash choice alone is worth, separated from everything else ([Whose hash](#whose-hash)).

It is dashed rather than a fifth hue because no fifth hue clears the colourblind-separation floor
against the other four - the best candidate is 2.7 apart from the blue under deuteranopia, where 8
is the floor - and because colour for the map and line style for the hash is the truer encoding
anyway. On the bar charts the same distinction is a diagonal hatch.

Every workload is measured twice, once with `uint64_t` keys and once with `std::string` keys of 8 to
135 bytes skewed towards short, and the charts come in pairs. The string half is not a formality: a
string lookup spends a large share of itself hashing
([measured](#what-the-hot-paths-are-bound-by-2026-09)) and compares behind a pointer the map has to
chase, so the four maps converge and whatever an index does well is diluted by work none of them can
avoid. That is the ceiling on what a better index can buy a string map, and it is worth knowing.

The value-size charts are **bar charts** and the table-size ones are lines, because six value sizes
are categories rather than a continuum: a line from 32 to 48 bytes draws an interpolation nobody
measured, and reading four maps against each other at one size is what that chart is for. Build and
iteration are **separate charts** rather than two panels of one, because they differ by two orders of
magnitude and on a shared axis the iteration is a flat line along the floor; each uses its two panels
for the two key types instead.

**The 50% find charts carry a warning, and it is not decoration.** Read them to see what an
unpredictable outcome costs, never to choose a map
([why](#a-50-hit-rate-ranks-maps-differently-from-both-its-parts-2026-09-06)). They stay because
that cost is real for a program whose hit rate really is unpredictable.

**3. Build and iteration, against mapped-value size** (`build_vs_value_size.svg`,
`iterate_vs_value_size.svg`). The axis that decides dense against flat, and it moves fast: boost
against this map on a build goes 1.37x at an 8 byte value to 2.10x at 64, and on iteration 10.5x
down to 2.3x, because a flat map writes the whole `value_type` into a scattered slot where a dense
map appends it to a vector in order. A suite that fixes the mapped type at `size_t` - as this one
did until 2026-09-03 - ranks the two families wrongly for `map<Key, SomeStruct>`. It stops at 64
bytes on purpose: at 200000 entries that is 14 MB of values and still in L3, where 128 bytes is
27 MB and is not, and past the cliff every line bends upward together and the chart stops being
about the value.

**4. Memory against mapped-value size, steady and peak** (`memory_vs_value_size.svg`). Against the
*value* size rather than the table size, because per entry memory barely moves with the entry count -
the size chart is sixteen identical octaves - while the ratio to a flat map is almost entirely a
function of the value. At a million entries, this map against boost:

| mapped value | steady | peak |
|---|---|---|
| 8 B | 1.19x | 1.48x |
| 32 B | 1.51x | 1.76x |
| 64 B | **1.65x** | **1.81x** |
| 256 B | **1.81x** | **1.86x** |

A flat map pays for its empty slots at the full width of the value; a dense one pays four bytes of
index for them. Charting the 8 byte case alone - which the first version of this chart did - shows
the design at its least impressive and invites the reader to conclude the dense layout buys little.

The peak is a separate panel because growth allocates the new array beside the old and only then
frees it, and it is where the gap is widest. Absolute numbers at a power of two, bytes per entry:

| | steady | peak |
|---|---|---|
| this map | **27.0** | 32.5 |
| robin hood (main) | 32.0 | 40.0 |
| 4.8.1 (January) | 32.0 | **32.0** |
| boost | 32.0 | 48.0 |

One row there is worth a second look: 4.8.1 peaks *lower* than today's main, 32 against 40, because
`8d0e17e` builds the new bucket array before releasing the old one. That is what makes growth
exception-safe, and a taller transient is its price.

None of this needs pinning or pairing, because an allocator that counts is exact. It was checked
twice over - once through the container's allocator, once through a replaced global `operator new`
with the maps on their default allocators - and the two agree to the byte. `./memory 20 6` still
writes the table-size view for anyone who wants the growth staircase.

What is deliberately **not** in the four: pure-miss lookups (they rank as hits do and are cheaper),
insert-and-erase (largely subsumed by churn, though it is on the page because half its operations
find nothing and `operator[]` is what most programs actually write), and the 50/50 find (on the page,
with a warning, never in a summary).

Every chart on `doc/charts.html` carries two paragraphs: what the workload actually does, and why it
is interesting - or, for two of them, why it is not. Those descriptions live in `dashboard.py` beside
the chart they describe rather than being duplicated here, so they cannot drift from it.

### `valuesize.cpp`, `memory.cpp` and `hash.cpp`

    valuesize <entries> <target interval> <key: 0 u64, 1 string>
    memory <max shift> <points per octave> <mode> <entries> <key>
    hash <max length> <target interval>

The other three tools `regen.sh` builds. `valuesize.cpp` times build and one iteration pass against
the mapped value's size. `memory.cpp` answers "how much does this map hold", one number per size,
against table size (mode 0) or value size (mode 1), counted through the allocator, so it is exact.
`hash.cpp` times the string hash against key length, as throughput and as latency, one length per
point. That makes the length dispatch perfectly predicted there, where the scored mix costs it 0.31
branch misses per hash; `hashstr` is the number that includes the dispatch.

### Drawing: `plot.py`, `mapsplot.py`, `dashboard.py`, `diagrams.py`

All four are stdlib only.

- `plot.py <csv> <out.svg> <title> <subtitle> [flags]` draws `sweep.cpp`'s and the other tools'
  CSVs.
- `mapsplot.py` draws and prints the `maps.sh` and `bench_readme.sh` CSVs: `bars`, `readme`,
  `memory`, `octave` and `hashlat` draw; `table`, `htmltable` and `swing` print; `merge` takes the
  median of independent runs. The docstring has the arguments.
- `dashboard.py` builds **`doc/charts.html`** from whatever CSVs are in `doc/`.
- `diagrams.py [--surface] [outdir]` draws the byte-level layout figures of every index in one house
  style. `diagrams.py --surface doc` regenerates `doc/index-structure.svg`, the figure in
  `design.md`; `--surface` makes it switch with GitHub's colour scheme. The other figures it writes
  there are ignored by git.

`doc/charts.html` puts every chart on one page, with a legend you click to show or hide a map.
Hiding is global - a map hidden in one chart is hidden in all of them, because the question a reader
has is about a map rather than about a panel - and the y axis rescales to what is left, which is the
point of hiding anything. Hide boost and the three lines that were squashed against the floor
separate.

```sh
scripts/ab/dashboard.py && xdg-open doc/charts.html
```

A crosshair reads exact numbers off the lines: nearest sample, one dot per visible series, and a
table sorted fastest first with each map's multiple of the fastest. Which series are hidden lives in
the URL, so `doc/charts.html#hide=boost,jan` is a link to a particular view of the data. It follows
the system light or dark scheme, and it is one self-contained file with no network access at runtime.

### `alloc_timeline.sh`: memory against time

```sh
scripts/ab/alloc_timeline.sh [-c compiler] [-l max-load-factor] [-n entries] [-u REV] [output-dir]
scripts/ab/alloc_timeline.sh -u v5.2.0 # measures, then draws doc/allocated_memory.png
```

[`memory.cpp`](#valuesizecpp-memorycpp-and-hashcpp) answers "how much does this map hold", one
number per size. This one answers "what does it hold *while it fills*", which is a different
question and the one `segmented_map` exists for: the transient at a doubling is memory a caller has
to have room for and that no steady figure reports. `-u` takes this library's headers from a
release, like `bench_readme.sh -u`. `-n` defaults to ten million entries.

Three things it does that an allocator-based count cannot, and the chart is wrong without any of
them. It counts **every** allocation the process makes, by replacing global `operator new` - a
container's own allocator never sees what a value type allocates for itself, and cannot be handed to
a map whose allocator is not a reachable template parameter. It charges each allocation what the
allocator **really** gave away, `malloc_usable_size` plus glibc's 8 byte chunk header, so the
rounding up to a 16 byte chunk is counted rather than estimated by a formula that has to guess the
allocator's version - and a size prefix of one's own is not a way out, since it changes the chunk it
is trying to measure. And it stamps each change with `std::chrono::steady_clock` **as it happens**,
so the x axis is elapsed time rather than a reconstruction, on a clock nothing can step underneath
it.

Two events are recorded that are not allocations, because without them the chart lies. One at the
end of the fill: a line otherwise ends at the last *allocation*, so a map that finished resizing
early and coasted to the end looks like it stopped there - boost's line ended at 0.34 s when its
fill ran to 0.41. And the teardown, so each line drops to zero where the map actually handed its
memory back, which for a dense map is two steps and for `segmented_map` is a walk down through its
segments.

`doc/allocated_memory.png` and `doc/allocated_memory.gnuplot` are committed; the CSVs behind them
are not. boost and abseil are drawn if they are installed and quietly left off if they are not.

## Per-issue harnesses

Each of these answers one question, and its result is in `notes/index-design.md` under the issue
number. Runtimes are on the 7950X unless noted; "-" means the script does not say.

| script | what it answers | issue | runtime | smoke |
|---|---|---|---|---|
| `segment_size.sh` | `segmented_map`'s segment size, apart from its page | #350 | ~50 min, full string grid | `-k u64 -b 1000 -o 10000 -v 'map\|seg4096$'` |
| `index_load.sh` | loading a map from its values and its index | #299 | ~12 min per compiler | `-n 10000 -r 1` |
| `mapped_view.sh` | a `map_view` over a mapped file | #301 | ~25 min per compiler | `-n 100000 -r 1` |
| `realloc_vector.sh` | a value container that grows with realloc | #391 | ~8 min + ~8 at 16M | `-b 1000 -r 1 -o 10000` |
| `huge_pages.sh` | the huge page allocator against `std::allocator` | #231 | - | - |
| `prefetch_lines.sh` | which lines of a block to prefetch | #252 | - | - |
| `small_hits.sh` | hits in tables of 1000 to 16000 entries, across releases | #346 | - | - |
| `small_maps.sh` + `small_maps_variants.py` | many maps of 0 to 32 entries | #304 | - | - |
| `clear_sparse.sh` | what `clear()` costs on a sparse table | #381 | ~40 min a pass per compiler (Threadripper 3995WX) | - |
| `unique.cpp` | uniquing a vector with `replace()` + `extract()` | - | - | - |
| `bulk_visit.cpp`, `range_insert.cpp`, `replace_bulk.cpp`, `merge.cpp` | the bulk pipelines | #242, #247, #248, #257 | - | built by hand |

```sh
scripts/ab/huge_pages.sh [-c COMPILER] [-k u64|str|big] [-w build|churn|find|ie] [-n SIZE] [-p] [rounds] [alloc...]
scripts/ab/prefetch_lines.sh [-c COMPILER] [-k group|big] [-s probe|full] [-n BLOCKS] [-r REPS] [rounds] [mode...]
AB_BUILD=/home/martinus/gra/x scripts/ab/small_hits.sh [ROUNDS] [REV...]          # default v4.5.0 origin/main; "wt" is the working tree
scripts/ab/small_maps_variants.py OUT && AB_BUILD=OUT scripts/ab/small_maps.sh 5 main=OUT/main two=OUT/two A8=OUT/A8
AB_BUILD=/home/martinus/gra/x scripts/ab/clear_sparse.sh [-r REV] [-c COMPILER] [PASSES]
```

- `huge_pages.sh` runs the score's own workloads on the map with each allocator in
  `huge_pages.cpp` (`std huge huge4 seg seghuge seghuge16 boost boosthuge`), interleaved round by
  round, medians. Defaults: churn, `u64`, 800000 entries, five rounds, `std` against `huge`. `-p`
  adds the two TLB counters per operation. Read the size axis: the allocator only puts blocks of
  2 MB and up on huge pages, so a 50000-entry table gains nothing.
- `prefetch_lines.sh` reads a 304 MiB array of `group_big` blocks the way a lookup reads one, seven
  rounds, the four modes #252 chose between, interleaved round by round. `-n 50000` asks it inside
  the cache.
- `small_hits.sh` builds `small_hits.cpp` for several revisions, both compilers, one binary each,
  and prints medians as ratios to the first revision. It builds against 4.x headers too. Also how
  `preferred_lane.patch` (#347, rejected) was measured: apply it to the tree and pass `wt`.
- `small_maps.sh` builds `small_maps.cpp` per header directory and prints build, lookup and destroy
  ns per map and the index's bytes per map. `small_maps_variants.py` writes the #304 prototypes.
- `clear_sparse.sh` puts `REV`'s header (default `origin/main`) against the working tree's, with and
  without `clear_per_entry_groups` set, four key kinds, hot, cold and in a fill-and-clear loop.
- `bulk_visit.cpp` (`<hit|half> <inline|plain|bulk> <n> [reps]`) compares a lookup loop, a
  materialised batch and `visit()`; measure a pipeline against `plain`, because the batch alone is
  worth 1.5x at four million entries. `range_insert.cpp` (`<loop|range> <n> [rounds]
  [reserved|grow] [dup-percent] [vector|list]`), `replace_bulk.cpp` (`<n> [rounds] [dup-percent]
  [warm|cold]`) and `merge.cpp` (`<loop|merge> <n> [rounds] [overlap-percent] [reserve]`) each time
  one bulk entry point against what a caller would write otherwise. Each file's header says how to
  read it and which macro picks string keys.

### A segmented_map's segment size, apart from the page it lands on (#350)

    AB_CORE=2 AB_BUILD=/home/martinus/gra/x scripts/ab/segment_size.sh -k str [-c g++] [-b 50000,200000,1000000,4000000] [-v regex]
    python3 scripts/ab/segment_size_table.py out.txt

One binary per variant: the plain map, power-of-two segments from 4 KB to 16 MB on `std::allocator`
and on `huge_page_allocator`, and `exact4096` - `segment_exact_page.patch` applied to a copy of
the header, `4096 / sizeof(T)` elements per segment, each one page-aligned page, indexed by a
division. `-k` picks the element: `u64` (16 bytes), `str` (40), `big` (72). The workloads are
`bench_readme.cpp`'s through `maps.h`: build and destroy inside the clock, find at half hits, churn,
iterate, and peak RSS of a build in a forked child, each an octave geomean. The table script prints
every variant as a ratio to the plain map. The full grid of one kind is 15 variants and ~50 minutes
for strings; `-v` cuts it (13 variants of `u64`: ~35 minutes). Smoke with
`-k u64 -b 1000 -o 10000 -v 'map|seg4096$'`. The numbers are in `notes/index-design.md`, "segment
size".

### Loading a map from its values and its index (#299)

    AB_CORE=2 AB_BUILD=/home/martinus/gra/x scripts/ab/index_load.sh [-c g++] [-k u64|str] [-n 1000000,4000000,16000000,64000000] [-r 7]

One binary per mode (`index_load.cpp` lists them): building by inserting, the owning constructor
with `trust::checked` and `trust::unchecked`, `map_view` with both, and `verify(spot)` and
`verify(full)`. The values and the index sit in 64-aligned memory before the clock starts; a mode
that builds a map hands it out of the clock to be destroyed, because freeing a million strings is
not a load. Prints the median ns per entry over the rounds and the peak RSS of one load in a forked
child, measured before the timed rounds (after them the arena is warm and the child reads near
zero). `u64` at the four default sizes and `str` at 1M and 4M take about 12 minutes per compiler.
Smoke with `-n 10000 -r 1`. The numbers are in `notes/index-design.md`, "Loading a map from its
values and its index".

### A map_view over a mapped file (#301)

    AB_CORE=2 AB_BUILD=/home/martinus/gra/x scripts/ab/mapped_view.sh [-c g++] [-n 1000000,4000000,16000000,64000000] [-r 7] [-p warm,cold,shared] [-m owning,view_file]

`map<uint64_t, uint64_t>` written to a file in `AB_BUILD` (on disk, not tmpfs), both arrays at
2 MB boundaries, then read back one way per binary (`mapped_view.cpp` lists them): `read()` into
the owning map on `std::allocator` and on `huge_page::map`, `map_view` over the file mapping lazily
and with `MAP_POPULATE`, over a copy on `MADV_HUGEPAGE` memory (the hugetlbfs proxy for a machine
without reserved huge pages), and on `MAP_HUGETLB` and `MADV_COLLAPSE` where the kernel gives them
(`unavailable`, or the same as the file mapping, when it does not: check `anon_huge_MB` and
`file_pmd_MB`). The `header_*` modes go through `mapped_view.h` itself: `mapping::file`,
`file_populated`, `huge_copy`, and `file` with `trust::checked`. `header_hugetlbfs` maps a copy of
the file on hugetlbfs and needs `UDM_HUGETLBFS_DIR` (a mount with reserved pages; `doc/usage.md`,
"Mapping a file", has the two commands); `hugetlb_MB` and, in the shared phase,
`huge_pages_taken_MB` say whether it took. Three phases: `warm` (1M hits a round after a pass over
every key, cycles and TLB counters from `perf_event_open` around the loop only), `cold` (load time
and the first 100000 hits, with the file in the page cache and evicted from it with
`POSIX_FADV_DONTNEED`), `shared` (two processes, RSS, file RSS and PSS each, and the file's pages in
the page cache by `mincore`). The default is twelve modes. Eight of them at the four default sizes
took about 25 minutes per compiler, most of it the evicted 64M lazy mapping (8.6 s per run). Smoke
with `-n 100000 -r 1`. The numbers are in `notes/index-design.md`, "A map_view over a mapped file".

### A value container that grows with realloc (#391)

    AB_CORE=2 AB_BUILD=/home/martinus/gra/x scripts/ab/realloc_vector.sh [-c clang++] [-k u64,big,str,vec] [-a glibc,tame] [-b 250000,1000000,4000000,16000000] [-w buildfree,rss] [-r rounds] [-o ops per cell] [-v regex] [-R rev]
    python3 scripts/ab/realloc_vector_table.py out.txt

One binary per (element, malloc setting, variant): `vector` (the plain map), `realloc`
(`realloc_map` from `include/ankerl/realloc_vector.h`), `segmented` (`segmented_map`, 4 KB
segments) and `reserved` (the plain map whose value vector is reserved to the final size before the
build, the ceiling of anything that only changes how the values grow). `-k` picks the element:
`u64` (16 bytes), `big` (72), `str` (the score's string keys) or `vec` (a one-element
`std::vector<int>` per value). `-R <rev>` adds `realloc_base`, the same container against that
revision's `include/`, for a change to which types it relocates (#410's string and vector run
compared those two, strings with `AB_EXTRA_FLAGS=-stdlib=libc++` in a Fedora container, since
libstdc++'s cannot relocate). `-a` picks the malloc settings: `glibc` leaves them alone, which is
what a program gets, and makes every growing block past 128 KB an mmap that realloc grows by
mremap; `tame` is the `tame_allocator()` every other harness here uses (mmap threshold 64 MB). The
workloads are a build + destroy inside the clock and the peak RSS of one build in a forked child,
both an octave geomean of five sizes. The table script prints every variant as a ratio to `vector`.
Three rounds of all 16 binaries at 250000, 1M and 4M take ~8 minutes, one round at 16M ~8 more;
`-v 'vector|realloc'` halves both. Smoke with `-b 1000 -r 1 -o 10000`. The numbers are in
`notes/index-design.md`, "A value container that grows with realloc".

`scripts/ab/realloc_vector_score.cpp` runs one of the score's five workloads on a map whose values
are in a `std::vector` (`-DUDM_RV=0`) or a `realloc_vector` (`-DUDM_RV=1`), one workload per process
for `perf stat`; the build line is in its header. A third argument `time` times the workload
in-process instead (the median of max(7, 0.3 s / one call) calls, with the checksum checked on each):
iterate and build take 2-7 ms per process, too short to time from outside. Alternate the two
binaries over several rounds, pinned. The numbers are in `notes/index-design.md`,
"`realloc_vector`'s growth is at the reserved ceiling" and "`realloc_vector` timed on its final code".

### Uniquing a vector: `replace()` + `extract()` against what a caller writes otherwise

`scripts/ab/unique.cpp` times five ways of taking the duplicates out of a
`std::vector<std::string>`: the dense set's `replace()` + `extract()`, which takes the caller's
vector as its own storage and hands it back, the same set built from the range and then extracted,
`boost::unordered_flat_set<std::string>` copied out into a fresh vector,
`boost::unordered_flat_set<std::string_view>` over the caller's vector with the compaction done
afterwards, and `std::sort` + `std::unique`. All five are checked against the same
order-independent checksum and the same unique count, so a variant that gets the answer wrong says
so instead of looking fast.

```sh
clang++ -O3 -DNDEBUG -std=c++17 -DUDM_AB_HAVE_BOOST -Iinclude -Itest -Itest/third-party \
    scripts/ab/unique.cpp "$build/nanobench.o" -o uq          # nanobench.o from test/app/nanobench.cpp
taskset -c 2 ./uq udm_replace 1000000 11 0                    # variant, n, rounds, duplicate percent
```

Variants: `udm_replace`, `udm_insert`, `boost`, `boost_view`, `sort`. Add `-DUDM_UNIQUE_U64` for a
second binary with `std::uint64_t` elements, which is how the duplicate-rate reversal was split into
the part that is the dedup walk and the part that is one `free` per duplicate removed: an integer has
no buffer to release, and there `replace()`'s lead erodes but never reverses. `boost_view` has no
meaning for integers and is not built.

The input vector is consumed by every variant, so it is rebuilt from a pool of the same strings
before each round, outside the clock, and the median round is reported with round zero dropped as
the warmup: a rebuild that faults carries a mean. **Every variant releases the input inside the
clock**, which the first version of this file got wrong: a variant that builds a separate set leaves
the caller holding all n elements, and destroying them is work the caller still has to do. Left
outside the clock it charges one variant a free per element and the others none, and it reversed a
column.

Use 31 rounds or more and read the `[min max]` the line prints beside the median. Eleven rounds read
86.78 ns for one cell that five later runs of the same binary put at 61.4 to 64.1, and a median with
no spread beside it let that through.

Sweep both axes. The size axis and the duplicate rate disagree about which variant wins, and a
single cell is not an answer - the numbers and what they decided are in `notes/index-design.md`
under "the duplicate rate that turns it over". `scripts/ab/replace_forward.patch` is the dedup walk
rewritten as a forward compaction, measured there and not applied.

## Real applications, re-run

When an issue or a user report names a real program, these re-run it with this map swapped in.

| directory or script | program | issue | how |
|---|---|---|---|
| [`osrm/`](osrm/README.md) | OSRM's end-to-end benchmarks, `std::unordered_map` against `segmented_map` and `map` | #319 | podman container, steps in its README |
| [`valhalla/`](valhalla/README.md) | Valhalla's CostMatrix with three containers | #318 | podman container, steps in its README |
| [`web-ifc/`](web-ifc/README.md) | web-ifc's IFC loader with `std::unordered_map`, 4.8.1, 5.1.0 and 5.3.1 | #320 | native build, steps in its README |
| `redpanda_lb.sh` | Redpanda's leader balancer benchmark | #317 | below |
| `mysqlish.cpp`, `mysql_except_replay.cpp` | MySQL 9.7.2's set operations, replayed | #321, #323 | below |
| [`shape_search/`](#shape_search-310) | which parts of the insert to inline | #310 | below |

The paths in `osrm/`, `valhalla/` and `web-ifc/` are hard-coded to this machine's `/home/martinus/gra/`.

### `redpanda_lb.sh`

    AB_BUILD=/home/martinus/gra/x scripts/ab/redpanda_lb.sh [ALTERNATIONS [ROUNDS]] -- REV...

`redpanda_lb.cpp` is Redpanda's `lb.random_generator` benchmark without Seastar, with the container
of `_current_leaders` as a template parameter: the six containers redpanda#17182 compared. The
script builds it against several revisions, both compilers, alternates the binaries (default 4
alternations of 30 rounds) and prints the median of the per-alternation medians in ms. It needs an
installed abseil (`ABSL_ROOT`) and pins to `AB_CORE`, default 2. `AB_DEFINES=-DUNIQUE_GROUPS` gives
every raft group its own id, as a real cluster has.

### MySQL

    g++ -O2 -DNDEBUG -std=c++17 -Iinclude scripts/ab/mysqlish.cpp -o mysqlish && taskset -c 2 ./mysqlish
    g++ -O2 -DNDEBUG -std=c++17 -Iinclude [-DDUMP=\"file\"] [-DPOLLUTE=N] scripts/ab/mysql_except_replay.cpp -o r && taskset -c 2 ./r

`mysqlish.cpp` replays the set-operation map of MySQL 9.7.2: `segmented_map<8-byte string key,
pointer>` built from empty, 49% of the keys new, instructions and cycles per emplace.
`mysql_except_replay.cpp` replays `EXCEPT`: phase 1 emplaces the first table's rows, phase 2 finds
the second's. `-DDUMP` reads the keys MySQL really hashed, which `mysql_except_dump.patch` writes
from a patched MySQL into the file named by `UDM_DUMP`. `-DPOLLUTE=N` reads N random cache lines
between operations, the way InnoDB's scan runs between two map calls. MySQL builds with `-O2`, so
these do too.

### `shape_search/` (#310)

    scripts/ab/shape_search/run.sh <gen|score CXX|udb3|ch FIRST LAST|corpus CXX|rank>

Which parts of the insert path are inlined into the caller and which are called, decided by
measurement. `gen.py` writes 16 headers, one per shape: four switches (`hit`, `miss`, `far`,
`flat`), each fixed for every compiler. Each stage measures all of them and appends rows to
`$SS/results.tsv`: the score's instructions, attractivechaos/udb3, the ClickHouse aggregation
benchmark, and the [caller corpus](#the-spill-trap-and-the-caller-corpus). `rank.py` grades every
shape by its worst ratio to the best shape on any timed metric, per compiler, and marks the Pareto
set. One stage per call, each under ~45 minutes, never two at once; about 3 hours in all. `SS`,
`UDB3` and `CH` name the work directory and the checkouts (on disk, not `/tmp`); `AB_CORE` defaults
to 2. The result is in `notes/index-design.md`, "shape search".

## Older results (dated findings)

These are measurements, not tool documentation, and each one is dated. They were taken with the
tools above. Later results are in `notes/index-design.md`, which is where new ones go.

### A year of it: 4.8.1 against today (2026-09-06)

`-r` takes any revision, so the harness answers "how far has this come" as easily as "did this
commit help". `3234af2` is where `main` stood on 1 January 2026 - version **4.8.1**, scalar robin
hood, no vector probe anywhere in it - against this branch, 12 paired epochs, `-b` for boost:

```sh
scripts/ab/run.sh -r 3234af2 -b all 12 | tee /tmp/year.txt
scripts/ab/summarize.py /tmp/year.txt
```

Above 1.00 today's header is faster.

| geomean over | clang 22 | gcc 16 |
|---|---|---|
| the score, 15 workloads | **1.467** | **1.434** |
| without the three iteration workloads | 1.603 | 1.570 |
| build | 1.883 | 1.612 |
| churn at a fixed size | 1.772 | 1.746 |
| find | 1.476 | 1.551 |
| insert and erase | 1.340 | 1.392 |

Per workload, clang then gcc: `build64` 2.60 and 2.06, `churn64` 2.16 and 2.09, `rhit64` 2.16 and
2.14, `churnbig` 1.99 and 1.93, `rmiss64` 1.98 and 1.76, `buildbig` 1.89 and 1.54, `find64` 1.67 and
1.83, `findbig` 1.64 and 1.78, down through the string workloads at 1.14-1.38 to iteration at
1.00-1.08, which nothing this year touched - 4.8.1 already iterated a dense vector.

Two things in that run are worth more than the geomean.

**The string hash got slower, and the same table proves it is the hash.** `hashstr` reads 0.96 under
clang and **0.93 under gcc**, whose interval excludes parity (written as a slowdown it was
1.05-1.09x). The control is in the row below it: boost is handed today's
`ankerl::unordered_dense::hash` explicitly, and boost moves with the candidate (0.92), so this is
not the map. The suspicion was that July's wyhash work - the independent tail lane for inputs over
48 bytes, and the two 8-byte reads for 8 to 16 - was tuned when every string key in the benchmark
was exactly 200 bytes, which is a thing this file's own history says was wrong with the keys and was
fixed in September. Not confirmed. **Later (2026-09-06):** the string hash was restructured the same
day and is faster than 4.8.1's under both compilers (`notes/index-design.md`, "The string hash
restructured").

**The lookup gain is mostly at high load, which is why it needs the size sweep to see.** One map per
binary so that nothing shares a translation unit, 20M unreplayed lookups each, nanoseconds per
all-hits `find()`:

| entries | load | 4.8.1 | robin hood (main) | this map |
|---|---|---|---|---|
| 33000 | 0.50 | 7.21 | 6.28 | **4.94** |
| 52000 | 0.79 | 14.26 | 8.79 | **5.95** |
| 132000 | 0.50 | 8.52 | 8.47 | **7.01** |
| 208000 | 0.79 | 16.98 | 10.50 | **7.62** |

At the emptiest a table gets, 4.8.1 is level with main and 1.2-1.5x behind this map; at the fullest
it is 1.6x behind main and 2.2-2.4x behind this map. The scored workloads sit near the top of that
range, which is where a table that grew naturally spends most of its life, and a chart sampled only
at powers of two would show the mild half of it.

### A 50% hit rate ranks maps differently from both its parts (2026-09-06)

A 50% hit rate is the maximum-entropy point of the hit-rate curve. It adds about half a branch
misprediction per lookup to every map - a flat tax that compresses exactly the differences a chart
exists to show - and it can *invert* the order of two maps.

Paired in one binary, 101 epochs, ms per 200000 lookups at 33000 entries (load 0.50):

| | main | this map | 4.8.1 |
|---|---|---|---|
| all hits | 1.367 | **1.089** | 1.552 |
| all misses | 0.811 | **0.649** | 0.650 |
| 50% hits | 2.037 | 1.753 | **1.725** |

This map is fastest on hits and fastest on misses (1.25x ahead of main on both), and *loses the mix*
by 1.6%. The counters say why: an unpredictable outcome costs a clean probe a fresh half
misprediction per lookup - this map goes from 0.026 per lookup on hits to 0.545 on the mix - and
costs a probe that already mispredicts 0.6 times on every hit almost nothing, 0.599 to 0.605. It is
not that 4.8.1 looks up faster; it is that it was already paying the bill. Making the benchmark's
own hit-or-miss select branchless does not move any of it, so this is the map's own "did I find it"
branch and not the harness's. A number that ranks two maps the opposite way from both of its own
components is not a summary of them.

Cost against hit rate, paired in one binary, us per 200000 lookups at 33000 entries (load 0.50):

| hits | main | this map | 4.8.1 |
|---|---|---|---|
| 0% | 855 | **666** | 782 |
| 10% | 1130 | **975** | 995 |
| 25% | 1500 | 1314 | **1275** |
| 50% | 2063 | 1736 | **1729** |
| 75% | 1737 | **1437** | 2013 |
| 100% | 1360 | **1125** | 1769 |

Every map peaks at 50%, because that is where the outcome branch is least predictable, and the
roughly half a misprediction per lookup it adds is paid by all of them. That is what compresses the
comparison: at 100% hits this map leads 4.8.1 by 1.57x and at 50% by 1.00x. At 26000 entries the
four maps span 3.08x on the all-hits chart and 2.11x on the 50% one. 4.8.1's window is 25-50% hits
*and* a load factor near 0.5, and inside it the margin is 0.4-3%; at the fullest a table gets, this
map wins at every hit rate by 1.3-2.1x.

None of that makes the mixed workload wrong to measure - a program doing membership tests it cannot
predict really does pay the misprediction, and a benchmark with a *predictable* hit sequence would be
worse, since it lets the predictor learn the probe
([the replay bug](#the-sweep-replayed-its-key-sequence-2026-09-06) wearing a different hat). It makes
it wrong to read *alone*. The scored suite already has all three points - `find64` at 50%, `rhit64`
at 100%, `rmiss64` at 0% - which is why the score never showed this inversion, and it is why
`find_hits_vs_size.svg` sits beside `find_vs_size.svg` on the size axis.

The consequence for reading `find_vs_size.svg`: it plots the mix, so at powers of two - where the
load is 0.5 and this effect is at its largest - the 4.8.1 line sits lowest, and that must not be
read as "4.8.1 looks up faster". `find_hits_vs_size.svg` is the same sweep with every lookup
hitting, and it settles the question: **4.8.1 is the slowest of the four maps at 164 of the 193
sample points**, is behind this map at every size below 440000, and swings 2.05-2.35x across an
octave where this map swings 1.07-1.28x. At 3251 entries and load 0.79 it costs 10.82 ns against this
map's 3.78. The eleven points where it does come out ahead are all above 440000 entries, where every
map is waiting on memory and the probe hardly matters.

### The sweep replayed its key sequence (2026-09-06)

**The sweep replayed its key sequence, and that made a branchy probe look 2.7x better than it is.**
Found 2026-09-06 when the 4.8.1 line came out *ahead* of this map and nobody believed it. Each
workload seeded its `Rng` inside the timed function, so all 400 epochs looked up the identical 20000
keys in the identical order - and made the identical hit-or-miss decisions - which a TAGE-style
predictor learns. Measured in one binary, replayed against a sequence that carries on across epochs,
per 20000 all-hits lookups at 33000 entries: main 118.6 against 120.8 us, this map 104.6 against
96.1, **4.8.1 79.8 against 154.1**. The benefit is almost entirely the branchy scalar probe's,
because that is the only one of the three with branches to mispredict - 0.575 per lookup against
0.02 for main and 0.024 for this map, counted with `perf` on one-map binaries.

It is the mistake this project's own notes record having fixed once already in the scored find
workload, reintroduced in this tool. What made the scored workloads safe and the sweep not was the
batch size: `find_all` did 10M lookups per epoch from one seed, far past what a predictor can hold,
while the sweep does 20000. `find_all` is a million lookups per epoch since 2026-09-12, so it is no
longer out of reach by size alone, and its rng moved into the table beside its map - carrying on
across epochs, exactly as the sweep's does. The sweep's rngs now live in a `state` beside each map
and carry on across epochs and across sample points. Cross-checked afterwards against
one-map-per-binary runs of the same workload, the fixed sweep agrees to 3-8% and orders the four
maps identically at every point; the replayed one did not.

The same trap hit an erase harness (2026-09-02): erasing the same keys in the same order every
repetition reported 0.003 mispredictions per erase and no gain from the vector shifts below, because
the predictor learned the order. Shuffle per repetition.

### Pairing does not make one run right point by point (2026-09)

**Pairing does not make a single run trustworthy point by point, and it took two sightings to work
out why.** First one of five find runs had this map alone reading 15-54% high at four adjacent sizes
- 4.59 ns at 64 entries against 2.86 to 3.03 in the other four - with intervals 0.5% wide saying
nothing was wrong and the other maps at their normal values. Then, when a fourth map was added,
boost read **4.72 ns at 128 entries against the 2.4-2.6 every other run of the same work gives**,
and stayed wrong from 128 up to about 8192. Same signature both times: one alternative, a stretch of
adjacent points, intervals that notice nothing, gone on re-measurement.

The cause is the sweep's own doing. It used to *grow* the maps through the sample points rather than
rebuild them, so each map's addresses depended on the whole interleaved history of the others'
allocations - and an unlucky layout, once arrived at, sat there until the next reallocation moved
it. Rebuilding each map from scratch at each point costs about a second across the whole sweep and
makes the points independent: a bad layout now spoils one of them, which reads as a spike that a
second run does not have, rather than as a smooth and plausible stretch of curve. The rule survives
the fix, because nothing makes one run right on its own: read a chart for its shape, and check a
surprising *point* against a second run before believing it.

### The size sweep's numbers (2026-09)

Nanoseconds per find with a 50% hit rate, the median epoch of the run that was committed then.
**Two tables, because one would lie.** A power of two is the *emptiest* a table ever is - it has
just doubled, so the load factor is about 0.5:

| entries | load | 4.8.1 | robin hood (main) | this map | boost |
|---|---|---|---|---|---|
| 4K | 0.50 | **7.22** | 8.56 | 7.92 | 7.80 |
| 64K | 0.50 | 9.36 | 11.14 | 9.92 | **9.18** |
| 1M | 0.50 | 42.45 | 50.41 | 40.33 | **32.64** |

And the last sample point before each doubling, which is the *fullest* the same table gets, and where
it spends most of its life:

| entries | load | 4.8.1 | robin hood (main) | this map | boost |
|---|---|---|---|---|---|
| 3251 | 0.79 | 9.79 | 9.90 | **8.16** | 8.76 |
| 26008 | 0.79 | 11.60 | 11.50 | **9.34** | 9.78 |
| 104032 | 0.79 | 14.25 | 13.38 | 10.94 | **10.91** |
| 832255 | 0.79 | 45.50 | 48.43 | 36.09 | **32.27** |

Point for point 4.8.1 runs from 0.91x of this map just after a doubling to 1.30x just before one.
The lookup work of the past year did not make the best case much faster; it removed the worst case.
The flatness is a statement about one map's own curve, not a comparison, and it survives as such.

#### How far each map swings across an octave

What to read off the charts, and the first thing is **which end of the sawtooth you are looking
at**. Over each fully sampled octave from 1K to 64K, cheapest point to dearest:

| workload | 4.8.1 | robin hood (main) | this map | boost |
|---|---|---|---|---|
| find | 1.26-1.59x | 1.11-1.28x | **1.04-1.14x** | 1.10-1.22x |
| churn | 2.53-3.29x | 1.39-1.98x | **1.06-1.36x** | 2.97-4.79x |
| insert and erase | 2.42-3.17x | 1.25-1.65x | **1.12-1.26x** | 2.27-3.37x |

This map is the flattest line on all three, and on the two that mutate it is not close: boost swings
by up to 4.8x across one octave of churn and this map by 1.36x. Robin hood's probe lengthens with the
load and boost's overflow bits only ever get set, so both are relieved only by growing; the group
index's counters come back down on every erase, which is the property the whole design exists for and
this is the picture of it.

#### Against boost and robin hood, over an octave

**Summarise across an octave, and never at a load factor you chose**
([why](#why-an-octave-of-sizes-and-not-one-size)). Quoting a ratio at "load 0.79" - the last point
before *this map* doubles - is a biased subsample: boost sizes differently, and it swings 4.2-6.1x
across its own octave, so reading this map at its fullest against boost at wherever its cycle
happened to be produced "this map is 2.2x ahead of boost on churn", which the geometric mean over
the same octave does not support. That claim stood here for a day and is retracted. The geomean,
this/boost and this/main, above 1.00 meaning the other map is ahead:

| workload | 1K | 32K | 208K | 524K |
|---|---|---|---|---|
| find, all hits | 1.17 / 0.75 | 1.29 / 0.73 | 1.15 / 0.74 | 1.25 / 0.70 |
| churn | 1.12 / 0.70 | 1.20 / 0.65 | 1.47 / 0.75 | 2.03 / 0.89 |
| insert and erase | **0.94** / 0.73 | 1.19 / 0.72 | 1.27 / 0.77 | 1.51 / 0.72 |

Boost is ahead on all three at every size but one: insert-and-erase at a thousand entries, where
the merged block put this map 6% ahead. Elsewhere boost leads by 1.12-1.17x at a thousand entries
and by 1.25-2.03x at half a million. On churn and insert-and-erase the reason is the erase: a dense
erase must close the hole it leaves in the value vector and find the moved element's slot with a
second probe, where boost probes once and marks the slot free. This map is ahead of robin hood
everywhere, by 1.1-1.5x. The dense answer to boost is the two charts boost is not on: 10.9x on
iteration, and a build that wins at every value size.

### What the hot paths are bound by (2026-09)

Ryzen 9 7950X, clang 22, default `-march`. A cost model that predicted every experiment of the
SSE2-probe work within a cycle or two: **cycles per operation ≈ 16 × branch mispredictions +
instructions / ~3.5**. The loops are front-end bound between mispredictions, so both terms matter
and nothing else does - the whole working set of the benchmark sits in L2.

- **u64 lookups are bounded by branch mispredictions.** The scalar probe branched once per bucket,
  so the *position* of a hit leaked into the branch pattern; on random lookups that was 1.35
  mispredictions per lookup, against 0.42 for boost's grouped scan. The SSE2 probe makes the
  outcome one data-dependent branch regardless of position: 0.70, and 35-80% faster.
- **String workloads are latency bound.** At ~167 instructions and ~110 cycles per lookup the
  reorder buffer holds barely one lookup, so anything on the dependency chain shows directly. The
  vector decision (`movmskps` → `tzcnt` → index load) adds ~10 cycles before the value load can
  issue where the scalar path's predicted branch let it issue at once.
- **Hashing is 33-38% of the string workloads**, measured against an 8 byte hash of the same keys:
  findstr 167 → 108 instructions and 110 → 68 cycles, iestr 187 → 121 and 120 → 80. Keys average
  ~50 bytes.
- **`hashstr` resolves a large change and not a small one.** It is a tight loop with nothing else
  in it, so which of the two hashes the A/B builds gets the better code layout matters more than a
  few percent of hashing. For the six-lane threshold it reported 1.01x *slower* twice, where the
  same two headers in separate binaries came out 2.6% faster in five pairs of five and `findstr`
  and `iestr` both resolved 1.01-1.02x faster. It resolved the short-path return, which was 5%,
  cleanly. Check a small change against the map workloads.

Numbers from that session, paired against main (ms; boost for scale). The string rows predate
2026-09-02: they were measured when every string key was 200 bytes, and the keys now run from 8 to
135. The u64 rows are unaffected.

| workload | main | SSE2 probe | boost |
|---|---|---|---|
| find64 | 78.6 | 48.0 | 40.1 |
| findstr (200 byte keys) | 218 | 210 | 182 |
| ie64 | 62.0 | 65.3 | 57.1 |
| iestr (200 byte keys) | 226 | 212 | 188 |
| rhit64 | 145 | 80 | 50 |
| rmiss64 | 48 | 35 | 28 |

### Where a table that only churns stands (2026-09-03)

**This is about the 4.x robin hood index**, which this header replaced on 2026-09-05. The group
index has no backward shift.

Every workload above measures a table that has just been built. `churn` measures one that never
grows again: filled to a fixed size, reserved, then erase-one/insert-one forever. Paired against
`boost::unordered_flat_map` with the same hash:

| workload | udm | boost | |
|---|---|---|---|
| churn64 | 12.10 ms | 9.16 ms | boost ahead 32% |
| churnstr | 30.50 ms | 29.48 ms | boost ahead 3% |

Both gaps are much narrower than the fresh-table ones (`rhit64` is 1.71x, `findstr` 1.07x), and the
reason is visible when the run is broken into rounds at 200000 entries. boost's lookups degrade to
1.31x of their fresh cost over three rounds and then snap back, and the round that repairs them
costs +7ns per operation while its bucket count does not change - an in-place rehash. The robin hood
map did not degrade at all: 0.91-1.00x across two million operations, flat churn cost. That is
backward shift deletion doing what it claims.

With string keys both degrade, to 1.41x and 1.71x, and that part is not the table - the u64 run
proves the robin hood table does not degrade. It is the heap the key bodies live on. It churned
strings 1.28x faster than boost at every round.

A run that measures only a fresh table is therefore systematically flattering to a design that
trades erase quality for lookup speed.

### Where inserting and erasing stand (2026-09-02)

**This is about the 4.x robin hood index.** `place_and_shift_up` and `erase_and_shift_down` are not
in the header any more.

`build64` is the weakest workload the score has, and it was added because nothing in the score grew
a table. Paired against `boost::unordered_flat_map` with the same hash, before the two vector
shifts in `place_and_shift_up` and `erase_and_shift_down` and after, with the integer keys
scrambled (see `notes/index-design.md`: the old ones hashed to a lattice and had nothing to shift):

| workload | before | after | boost |
|---|---|---|---|
| build64 | 6.88 ms | **6.14 ms** | 4.83 ms |
| buildstr | 11.26 ms | **10.66 ms** | 13.36 ms |
| ie64 | 10.79 M op/s | **11.61 M op/s** | 13.89 M op/s |
| iestr | 4.53 M op/s | **4.70 M op/s** | 5.19 M op/s |

Growth is not the whole of it. Inserting 200000 `uint64_t` keys into a table that already reserved
the room cost 52.4 cycles and 101.5 instructions here against boost's 22.6 and 73.5, and the
difference was **0.61 branch mispredictions per insert against 0.10**; erasing them again cost
63.6 cycles and 0.60 mispredictions against boost's 25.0 and 0.10. Both came from the robin hood
shift. Measured over 8 million of each, 73% shift no bucket, 11% shift one, and the rest spread
out, so "is this bucket occupied", asked once per bucket, is a coin flip the predictor cannot win.
boost never moves an element once placed.

The vector shifts ask it once for four buckets and blend the answer, the same trade the probe
made: 0.24 mispredictions and 46.3 cycles per insert for 126 instructions, 0.26 and 54.5 per erase
for 133. The gain grows as the table gets more chains to shift, and on a table erased from full to
empty it is 27% at 10000 entries and 7% at 200000. What is left of the gap to boost is the second
container and the shifting itself; see the dead ends in `notes/index-design.md` for what did not
work on it. Measuring it needs shuffled erase orders (see
[the replay bug](#the-sweep-replayed-its-key-sequence-2026-09-06)).
