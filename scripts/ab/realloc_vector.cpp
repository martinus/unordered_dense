// Growing the value container with realloc instead of allocate-move-free (#391).
//
//   realloc_vector <buildfree|rss|maxlat> <base> [ops]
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
//                   the ceiling of anything that only changes how the values grow,
//                   4: map on boost::container::virtual_vector (joaquintides/virtual_vector, not
//                   yet in Boost; realloc_vector.sh's AB_VIRTUAL_VECTOR says where), address
//                   space for 2^30 values reserved up front and committed as the vector doubles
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

#if UDM_RV_VARIANT == 4
#    include <boost/container/virtual_vector.hpp>
#endif

#include <algorithm>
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

#if UDM_RV_VARIANT == 4
// The map default-constructs its container, or builds it from an allocator; virtual_vector has
// neither constructor, as it needs its maximum capacity. 2^30 values is 16 GB or 72 GB of address
// space, far above any size run here, and reserving it costs one mmap whatever its size.
template <class T>
struct virtual_values : boost::container::virtual_vector<T> {
    using base = boost::container::virtual_vector<T>;
    static constexpr std::size_t max_capacity = std::size_t{1} << 30U;
    virtual_values()
        : base(max_capacity) {}
    explicit virtual_values(typename base::allocator_type const& a)
        : base(max_capacity, a) {}
};
#endif

#if UDM_RV_VARIANT == 1
using raw_map = ud::realloc_map<one_key, one_val>;
#elif UDM_RV_VARIANT == 4
using raw_map = ud::map<one_key, one_val, ud::hash<one_key>, std::equal_to<one_key>, virtual_values<pair_t>>;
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

// The slowest single insert of one build, in microseconds: every insert timed on its own, so the
// clock's cost is in every one of them and the maximum is the growth's spike (the index doubling,
// the values relocating or committing). `reserved` grows only its index, so its maximum is the
// index's share.
ANKERL_UNORDERED_DENSE_NOINLINE auto build_one_maxlat(map_t& m, pools<one_key> const& p) -> double {
#if UDM_RV_VARIANT == 3
    auto v = std::vector<pair_t>();
    v.reserve(p.present.size());
    m.m.replace(std::move(v));
#endif
    auto worst = clock_t_::duration::zero();
    for (auto const& k : p.present) {
        auto const t0 = clock_t_::now();
        m.insert(k, 1);
        auto const dt = clock_t_::now() - t0;
        worst = dt > worst ? dt : worst;
    }
    return std::chrono::duration<double, std::micro>(worst).count();
}

// ns per entry at one size, bytes per entry for `rss`, or for `maxlat` the median over the builds
// of each build's slowest insert in microseconds. One discarded round first: the first size of an
// octave otherwise pays the process's first touch of every page (bench_readme.cpp).
auto one_size(std::string const& work, std::size_t n, std::size_t target_ops) -> double {
    auto p = pools<one_key>(n);

    auto once = [&]() -> double {
        if (work == "maxlat") {
            auto const builds = std::max<std::size_t>(5, std::min<std::size_t>(21, target_ops / n + 1)) | 1U;
            auto worst = std::vector<double>();
            for (std::size_t i = 0; i < builds; ++i) {
                auto m = map_t();
                worst.push_back(build_one_maxlat(m, p));
            }
            std::sort(worst.begin(), worst.end());
            return worst[worst.size() / 2];
        }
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

    if (work != "buildfree") {
        return once(); // rss is deterministic, maxlat already takes the median of several builds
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
        std::printf("usage: %s <buildfree|rss|maxlat> <base> [ops]\n", argv[0]);
        return 1;
    }
    auto const work = std::string(argv[1]);
    if (work != "buildfree" && work != "rss" && work != "maxlat") {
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
