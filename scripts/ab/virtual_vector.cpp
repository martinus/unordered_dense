// push_back into a bare vector: std::vector, realloc_vector, boost::container::virtual_vector
// (joaquintides/virtual_vector, proposed for Boost) and a std::vector reserved to the final size.
// virtual_vector.sh builds and runs it; realloc_vector.cpp does the same inside a map.
//
//   virtual_vector <buildfree|maxlat|rss> <base> [ops]
//
// One variant per binary:
//
//   UDM_VV_KIND     0: 4 byte int, 1: 16 byte pair, 2: 72 byte struct (the map harness's two pairs,
//                   and virtual_vector's README's int)
//   UDM_VV_VARIANT  0: std::vector, 1: realloc_vector, 2: virtual_vector with address space for 2^30
//                   elements reserved, 3: std::vector reserved to the final size before the build
//
// buildfree: ns per element of n push_backs plus the destructor, builds repeated to `ops`
// elements, one discarded round first. maxlat: the slowest single push_back of one build in
// microseconds, each push_back timed on its own, the median over 5-21 builds. rss: peak resident
// bytes per element of one build, in a forked child. Each prints five sizes over an octave from
// `base` and their geomean. glibc's own malloc settings: a growing block past 128 KB is on its own
// mapping, freed back to the kernel, so a repeated build is as cold as the first.
#include "max_rss.h"

#include <ankerl/realloc_vector.h>

#if UDM_VV_VARIANT == 2
#    include <boost/container/virtual_vector.hpp>
#endif

#include <third-party/nanobench.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#ifndef UDM_VV_KIND
#    define UDM_VV_KIND 1
#endif
#ifndef UDM_VV_VARIANT
#    define UDM_VV_VARIANT 0
#endif

namespace {

namespace ud = ankerl::unordered_dense;

#if UDM_VV_KIND == 0
using elem_t = int;
#elif UDM_VV_KIND == 1
using elem_t = std::pair<std::uint64_t, std::uint64_t>;
#else
struct elem_t {
    std::uint64_t v[9];
};
#endif
static_assert(ud::is_trivially_relocatable_v<elem_t>);

auto make(std::size_t i) -> elem_t {
#if UDM_VV_KIND == 0
    return static_cast<int>(i);
#elif UDM_VV_KIND == 1
    return {i, i};
#else
    return {{i, i, i, i, i, i, i, i, i}};
#endif
}

#if UDM_VV_VARIANT == 1
using vec_t = ud::realloc_vector<elem_t>;
#elif UDM_VV_VARIANT == 2
using vec_t = boost::container::virtual_vector<elem_t>;
#else
using vec_t = std::vector<elem_t>;
#endif

auto make_vec(std::size_t n) -> vec_t {
#if UDM_VV_VARIANT == 2
    static_cast<void>(n);
    return vec_t(std::size_t{1} << 30U);
#elif UDM_VV_VARIANT == 3
    auto v = vec_t();
    v.reserve(n);
    return v;
#else
    static_cast<void>(n);
    return vec_t();
#endif
}

using clock_t_ = std::chrono::steady_clock;

auto octave_size(std::size_t base, std::size_t i) -> std::size_t {
    return static_cast<std::size_t>(static_cast<double>(base) * std::pow(2.0, static_cast<double>(i) / 5.0));
}

// Out of line in every variant, as realloc_vector.cpp's build_one (the inlining lesson there).
ANKERL_UNORDERED_DENSE_NOINLINE auto build_one(std::size_t n) -> std::size_t {
    auto v = make_vec(n);
    for (std::size_t i = 0; i < n; ++i) {
        v.push_back(make(i));
    }
    ankerl::nanobench::doNotOptimizeAway(v.data());
    return v.size();
}

ANKERL_UNORDERED_DENSE_NOINLINE auto build_one_maxlat(std::size_t n) -> double {
    auto v = make_vec(n);
    auto worst = clock_t_::duration::zero();
    for (std::size_t i = 0; i < n; ++i) {
        auto const t0 = clock_t_::now();
        v.push_back(make(i));
        auto const dt = clock_t_::now() - t0;
        worst = dt > worst ? dt : worst;
    }
    ankerl::nanobench::doNotOptimizeAway(v.data());
    return std::chrono::duration<double, std::micro>(worst).count();
}

auto one_size(std::string const& work, std::size_t n, std::size_t target_ops) -> double {
    auto once = [&]() -> double {
        if (work == "rss") {
            return max_rss::of([&] {
                       ankerl::nanobench::doNotOptimizeAway(build_one(n));
                   }) /
                   static_cast<double>(n);
        }
        if (work == "maxlat") {
            auto const builds = std::max<std::size_t>(5, std::min<std::size_t>(21, target_ops / n + 1)) | 1U;
            auto worst = std::vector<double>();
            for (std::size_t i = 0; i < builds; ++i) {
                worst.push_back(build_one_maxlat(n));
            }
            std::sort(worst.begin(), worst.end());
            return worst[worst.size() / 2];
        }
        auto const builds = target_ops / n + 1;
        auto acc = std::size_t{0};
        auto const t0 = clock_t_::now();
        for (std::size_t i = 0; i < builds; ++i) {
            acc += build_one(n);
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
    if (argc < 3) {
        std::printf("usage: %s <buildfree|maxlat|rss> <base> [ops]\n", argv[0]);
        return 1;
    }
    auto const work = std::string(argv[1]);
    if (work != "buildfree" && work != "rss" && work != "maxlat") {
        std::fprintf(stderr, "unknown workload %s\n", work.c_str());
        return 2;
    }
    auto const base = static_cast<std::size_t>(std::strtoull(argv[2], nullptr, 10));
    auto const ops = argc > 3 ? static_cast<std::size_t>(std::strtoull(argv[3], nullptr, 10)) : std::size_t{30'000'000};
    auto acc = 0.0;
    std::printf("%s %zu", work.c_str(), base);
    for (std::size_t i = 0; i < 5; ++i) {
        auto const v = one_size(work, octave_size(base, i), ops);
        acc += std::log(v);
        std::printf(" %.4f", v);
    }
    std::printf(" geomean %.4f\n", std::exp(acc / 5.0));
    return 0;
}
