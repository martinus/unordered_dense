// What merge() costs when its source holds a few entries in an index made for many (a table that shrank, or was
// reserved): it resets the whole index of the source once anything was taken. Next to it clear(clear_mode::sparse) on the
// same source, which costs what the table holds (#381).
//
//   clang++ -O3 -DNDEBUG -std=c++17 -Iinclude scripts/ab/merge_sparse_source.cpp -o m && taskset -c 2 ./m   # 2 seconds
//
// peak: what the source was reserved for, 0 is not at all. taken: how many of the held entries the destination does
// not have. Medians of 101 to 1001 rounds, only the merge inside the clock.
#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <vector>
using map_t = ankerl::unordered_dense::map<std::uint64_t, std::uint64_t>;
using clk = std::chrono::steady_clock;
template <class F>
double once(F f) {
    auto a = clk::now();
    f();
    return std::chrono::duration<double, std::nano>(clk::now() - a).count();
}
__attribute__((noinline)) void do_merge(map_t& d, map_t& s) {
    d.merge(s);
}
__attribute__((noinline)) void do_clear(map_t& s, ankerl::unordered_dense::clear_mode m) {
    s.clear(m);
}
// held entries in a source whose index was made for peak; `taken` of them are not in the destination
double merge_ns(std::size_t peak, std::size_t held, std::size_t taken) {
    map_t src;
    if (peak)
        src.reserve(peak);
    std::vector<double> t;
    auto rounds = peak >= 1000000 ? 101 : 1001;
    std::uint64_t salt = 1;
    for (int r = 0; r < rounds; ++r) {
        src.clear(ankerl::unordered_dense::clear_mode::reset);
        map_t dst;
        dst.reserve(4 * held);
        salt += 1000003;
        for (std::size_t i = 0; i < held; ++i) {
            auto k = salt + i * 7919;
            src.try_emplace(k, i);
            if (i >= taken)
                dst.try_emplace(k, i);
        }
        t.push_back(once([&] {
            do_merge(dst, src);
        }));
        if (dst.size() != held || src.size() != held - taken)
            std::abort();
    }
    std::nth_element(t.begin(), t.begin() + rounds / 2, t.end());
    return t[rounds / 2];
}
double clear_ns(std::size_t peak, std::size_t held) {
    map_t src;
    if (peak)
        src.reserve(peak);
    std::vector<double> t;
    int rounds = 201;
    for (int r = 0; r < rounds; ++r) {
        for (std::size_t i = 0; i < held; ++i)
            src.try_emplace(i * 7919 + r, i);
        t.push_back(once([&] {
            do_clear(src, ankerl::unordered_dense::clear_mode::sparse);
        }));
    }
    std::nth_element(t.begin(), t.begin() + rounds / 2, t.end());
    return t[rounds / 2];
}
int main() {
    std::printf("%10s %6s %6s %12s %12s\n", "peak", "held", "taken", "merge ns", "sparse clear ns");
    for (std::size_t held : {2, 16, 1000})
        for (std::size_t taken : {std::size_t{0}, std::size_t{1}, held})
            for (std::size_t peak : {0, 10000, 100000, 1000000, 4000000})
                if (peak == 0 || peak > held)
                    std::printf("%10zu %6zu %6zu %12.0f %12.0f\n",
                                peak,
                                held,
                                taken,
                                merge_ns(peak, held, taken),
                                clear_ns(peak, held));
}
