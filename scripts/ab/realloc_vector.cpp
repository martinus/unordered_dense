// Growing the value container with realloc instead of allocate-move-free (#391).
//
//   realloc_vector <buildfree|rss> <base> [ops]
//
// One variant per binary, picked by three macros, so that no two variants share a code layout or
// an allocator state:
//
//   UDM_RV_KIND     0: map<uint64_t, size_t> (16 byte pair), 2: map<uint64_t, big_value> (72),
//                   1: map<std::string, size_t> (the score's string keys, 8-135 bytes skewed short),
//                   3: map<uint64_t, std::vector<int>> (a one-element vector per value)
//   UDM_RV_VARIANT  0: map (std::vector), 1: realloc_map (realloc_vector as AllocatorOrContainer),
//                   2: segmented_map (4096 byte segments), 3: map whose value vector is reserved
//                   to the final size before the build (replace() with an empty reserved vector),
//                   the ceiling of anything that only changes how the values grow
//   UDM_RV_TAME     1: workloads::tame_allocator() (mmap threshold 64 MB), 0: glibc's defaults,
//                   where the dynamic mmap threshold puts every growing vector past 128 KB on mmap
//                   and realloc becomes mremap
//
// The realloc variant is include/ankerl/realloc_vector.h's realloc_map, the container that ships.
// realloc_vector.sh's `realloc_base` variant is the same source against another revision's header,
// for a change to which types it relocates; each run prints to stderr whether its pair relocates.
//
// The keys and the octave are bench_readme.cpp's (maps.h): build and destroy inside the clock, peak
// resident memory of a build in a forked child.
#include "max_rss.h"

#include "maps.h"

#include <ankerl/realloc_vector.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#ifndef UDM_RV_KIND
#    define UDM_RV_KIND 0
#endif
#ifndef UDM_RV_VARIANT
#    define UDM_RV_VARIANT 0
#endif
#ifndef UDM_RV_TAME
#    define UDM_RV_TAME 1
#endif

namespace {

using namespace udm_maps;
namespace ud = ankerl::unordered_dense;

#if UDM_RV_KIND == 1
using one_key = std::string;
#else
using one_key = std::uint64_t;
#endif
#if UDM_RV_KIND == 2
using one_val = workloads::big_value;
#elif UDM_RV_KIND == 3
using one_val = std::vector<int>;
#else
using one_val = std::size_t;
#endif
using pair_t = std::pair<one_key, one_val>;
static_assert(UDM_RV_KIND == 1 || UDM_RV_KIND == 3 || ud::is_trivially_relocatable_v<pair_t>);

#if UDM_RV_VARIANT == 1
using raw_map = ud::realloc_map<one_key, one_val>;
#elif UDM_RV_VARIANT == 2
using raw_map = ud::segmented_map<one_key, one_val>;
#else
using raw_map = ud::map<one_key, one_val>;
#endif
using map_t = stl_like<raw_map>;
static_assert(UDM_RV_VARIANT != 1 || std::is_same_v<raw_map::value_container_type, ud::realloc_vector<pair_t>>);

using clock_t_ = std::chrono::steady_clock;

auto octave_size(std::size_t base, std::size_t i) -> std::size_t {
    return static_cast<std::size_t>(static_cast<double>(base) * std::pow(2.0, static_cast<double>(i) / 5.0));
}

// Out of line in every variant, so that each gets the same inlining around its insert loop.
// Without it gcc inlined this into the timing lambda for `vector` and `realloc` but not for
// `reserved` (its reserve made it too large), and only there inlined the insert's miss path: the
// other two read 9-16% slower at 4M for that alone (notes/index-design.md, "realloc_vector timed
// on its final code").
ANKERL_UNORDERED_DENSE_NOINLINE void build_one(map_t& m, pools<one_key> const& p) {
#if UDM_RV_VARIANT == 3
    auto v = std::vector<pair_t>();
    v.reserve(p.present.size());
    m.m.replace(std::move(v));
#endif
    fill(m, p);
}

// ns per entry at one size, or bytes per entry for `rss`. One discarded round first: the first
// size of an octave otherwise pays the process's first touch of every page (bench_readme.cpp).
auto one_size(std::string const& work, std::size_t n, std::size_t target_ops) -> double {
    auto p = pools<one_key>(n);

    auto once = [&]() -> double {
        if (work == "rss") {
            return max_rss::of([&] {
                       auto m = map_t();
                       build_one(m, p);
                       ankerl::nanobench::doNotOptimizeAway(m.size());
                   }) /
                   static_cast<double>(n);
        }
        auto const builds = target_ops / n + 1;
        auto acc = std::size_t{0};
        auto const t0 = clock_t_::now();
        for (std::size_t i = 0; i < builds; ++i) {
            auto m = map_t();
            build_one(m, p);
            acc += m.size();
        }
        auto const t1 = clock_t_::now();
        ankerl::nanobench::doNotOptimizeAway(acc);
        return static_cast<double>((t1 - t0).count()) / static_cast<double>(builds * n);
    };

    if (work == "rss") {
        return once();
    }
    once();
    return once();
}

} // namespace

auto main(int argc, char** argv) -> int {
    if (UDM_RV_TAME != 0) {
        workloads::tame_allocator();
    }
    if (argc < 3) {
        std::printf("usage: %s <buildfree|rss> <base> [ops]\n", argv[0]);
        return 1;
    }
    auto const work = std::string(argv[1]);
    if (work != "buildfree" && work != "rss") {
        std::fprintf(stderr, "unknown workload %s\n", work.c_str());
        return 2;
    }
    auto const base = static_cast<std::size_t>(std::strtoull(argv[2], nullptr, 10));
    auto const ops = argc > 3 ? static_cast<std::size_t>(std::strtoull(argv[3], nullptr, 10)) : std::size_t{3'000'000};
    auto acc = 0.0;
    std::fprintf(stderr, "relocates %d\n", ud::is_trivially_relocatable_v<pair_t> ? 1 : 0);
    std::printf("%s %zu", work.c_str(), base);
    for (std::size_t i = 0; i < 5; ++i) {
        auto const v = one_size(work, octave_size(base, i), ops);
        acc += std::log(v);
        std::printf(" %.4f", v);
    }
    std::printf(" geomean %.4f\n", std::exp(acc / 5.0));
    return 0;
}
