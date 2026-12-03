// The score's workloads (test/bench/workloads.h) on a map whose values are in a std::vector or in a
// realloc_vector, one workload per process, for perf stat (#391):
//
//   R=$(git rev-parse --show-toplevel)
//   for v in 0 1; do clang++ -O3 -DNDEBUG -std=c++20 -w -DUDM_NO_ABSL -DUDM_RV=$v -I$R/include -I$R/test \
//       $R/scripts/ab/realloc_vector_score.cpp nanobench.o -o rv_score$v; done
//   perf stat -e instructions:u ./rv_score1 <u64|str|big> <insert_erase|iterate|build|churn|find_50>
//   taskset -c 2 ./rv_score1 <map> <workload> time      # in-process time, see below
//
// nanobench.o: a TU with ANKERL_NANOBENCH_IMPLEMENT that includes third-party/nanobench.h. Each run
// prints the workload's checksum, so two variants can be checked against each other.
//
// `time`: one call, then max(7, 0.3 s / that call) more, and the median call in ms. A process runs
// iterate and build in 2-7 ms, which perf stat cannot time against its own start-up; alternate the
// two binaries over several rounds (notes/index-design.md, "realloc_vector timed on its final code").
#include <ankerl/realloc_vector.h>
#include <bench/workloads.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace ud = ankerl::unordered_dense;

#ifndef UDM_RV
#    define UDM_RV 1
#endif

template <class K, class V>
#if UDM_RV
using map_t = ud::map<K, V, ud::hash<K>, std::equal_to<K>, ud::realloc_vector<std::pair<K, V>>>;
#else
using map_t = ud::map<K, V, ud::hash<K>>;
#endif

template <class Map>
auto run(char const* w) -> std::size_t {
    if (std::strcmp(w, "insert_erase") == 0) {
        auto r = workloads::insert_erase<Map>();
        return r.erased + r.size;
    }
    if (std::strcmp(w, "iterate") == 0) {
        return workloads::iterate<Map>();
    }
    if (std::strcmp(w, "build") == 0) {
        return workloads::build<Map>();
    }
    if (std::strcmp(w, "churn") == 0) {
        return workloads::churn<Map>();
    }
    if (std::strcmp(w, "find_50") == 0) {
        return workloads::find_50<Map>();
    }
    std::fprintf(stderr, "unknown workload %s\n", w);
    std::exit(2);
}

auto run_map(std::string const& t, char const* w) -> std::size_t {
    if (t == "u64") {
        return run<map_t<std::uint64_t, std::size_t>>(w);
    }
    if (t == "str") {
        return run<map_t<std::string, std::size_t>>(w);
    }
    if (t == "big") {
        return run<map_t<std::uint64_t, workloads::big_value>>(w);
    }
    std::fprintf(stderr, "unknown map %s\n", t.c_str());
    std::exit(1);
}

auto main(int argc, char** argv) -> int {
    if (argc < 3) {
        std::fprintf(stderr, "usage: %s <u64|str|big> <insert_erase|iterate|build|churn|find_50> [time]\n", argv[0]);
        return 1;
    }
    auto const t = std::string(argv[1]);
    if (argc < 4 || std::strcmp(argv[3], "time") != 0) {
        std::printf("%zu\n", run_map(t, argv[2]));
        return 0;
    }
    using clock = std::chrono::steady_clock;
    auto const t0 = clock::now();
    auto const checksum = run_map(t, argv[2]);
    auto const first = std::chrono::duration<double>(clock::now() - t0).count();
    auto const reps = std::max(7, static_cast<int>(0.3 / first));
    auto ms = std::vector<double>();
    for (int i = 0; i < reps; ++i) {
        auto const a = clock::now();
        if (run_map(t, argv[2]) != checksum) {
            std::fprintf(stderr, "checksum changed between calls\n");
            return 1;
        }
        ms.push_back(std::chrono::duration<double, std::milli>(clock::now() - a).count());
    }
    std::sort(ms.begin(), ms.end());
    std::printf("%s %s %.4f ms median of %d, checksum %zu\n", argv[1], argv[2], ms[ms.size() / 2], reps, checksum);
    return 0;
}
