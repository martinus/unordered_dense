// The score's workloads (test/bench/workloads.h) on a map whose values are in a std::vector or in a
// realloc_vector, one workload per process, for perf stat (#391):
//
//   R=$(git rev-parse --show-toplevel)
//   for v in 0 1; do clang++ -O3 -DNDEBUG -std=c++20 -w -DUDM_NO_ABSL -DUDM_RV=$v -I$R/include -I$R/test \
//       $R/scripts/ab/realloc_vector_score.cpp nanobench.o -o rv_score$v; done
//   perf stat -e instructions:u ./rv_score1 <u64|str|big> <insert_erase|iterate|build|churn|find_50>
//
// nanobench.o: a TU with ANKERL_NANOBENCH_IMPLEMENT that includes third-party/nanobench.h. Each run
// prints the workload's checksum, so two variants can be checked against each other.
#include <ankerl/realloc_vector.h>
#include <bench/workloads.h>

#include <cstdio>
#include <cstring>
#include <string>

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

auto main(int argc, char** argv) -> int {
    if (argc < 3) {
        std::fprintf(stderr, "usage: %s <u64|str|big> <insert_erase|iterate|build|churn|find_50>\n", argv[0]);
        return 1;
    }
    auto const t = std::string(argv[1]);
    auto r = std::size_t{0};
    if (t == "u64") {
        r = run<map_t<std::uint64_t, std::size_t>>(argv[2]);
    } else if (t == "str") {
        r = run<map_t<std::string, std::size_t>>(argv[2]);
    } else if (t == "big") {
        r = run<map_t<std::uint64_t, workloads::big_value>>(argv[2]);
    } else {
        return 1;
    }
    std::printf("%zu\n", r);
    return 0;
}
