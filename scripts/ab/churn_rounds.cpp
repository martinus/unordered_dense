// The score's churn workload (test/bench/workloads.h) on its own, for the three scored key types, at
// 50000 entries (the score's size) and with `big` also at 800000 (past L2). One header per binary:
// churn_rounds.sh compiles this once per source tree.
//
// Prints ns, instructions, cycles and branch misses per churn round (one erase, one insert, two finds
// at half hits), the initial fill included as it is in the score. The instruction column is
// deterministic and decides anything under a few percent; the time column needs a quiet machine.
#include <ankerl/unordered_dense.h>
#include <bench/workloads.h>
#include <third-party/nanobench.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>

namespace {

template <typename Map, size_t N>
void one(char const* name) {
    ankerl::nanobench::Bench b;
    b.output(nullptr).performanceCounters(true).minEpochIterations(1).epochs(5);
    double const per_round = 1.0 / (4.0 * static_cast<double>(N)); // workloads::churn runs 4 * N rounds
    size_t sink = 0;
    b.run(name, [&] {
        sink += workloads::churn<Map, N>();
    });
    auto const& r = b.results().front();
    using m = ankerl::nanobench::Result::Measure;
    std::printf("%-9s %8zu  ns %8.2f  ins %8.2f  cyc %8.2f  bmiss %6.3f  (%zu)\n",
                name,
                N,
                r.median(m::elapsed) * 1e9 * per_round,
                r.median(m::instructions) * per_round,
                r.median(m::cpucycles) * per_round,
                r.median(m::branchmisses) * per_round,
                sink % 97);
}

} // namespace

auto main(int argc, char** argv) -> int {
    bool const big = argc > 1 && std::string(argv[1]) == "big";
    using u64 = ankerl::unordered_dense::map<uint64_t, size_t>;
    using str = ankerl::unordered_dense::map<std::string, size_t>;
    using bigv = ankerl::unordered_dense::map<uint64_t, workloads::big_value>;
    one<u64, 50000>("churn64");
    one<str, 50000>("churnstr");
    one<bigv, 50000>("churnbig");
    if (big) {
        one<u64, 800000>("churn64");
        one<str, 800000>("churnstr");
        one<bigv, 800000>("churnbig");
    }
}
