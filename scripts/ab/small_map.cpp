// Many maps of 1 to 32 entries: build, find hit and miss, iterate, move, copy, erase half, destroy.
// One binary per map type (small_map, or map with -DDENSE), key (uint64_t, or std::string with
// -DSTRING_KEY) and compiler; small_map.sh builds and runs them.
//
//   small_map time    -> "<op>.<size>.<hot|cold> <ns per map>"; hot is 1000 maps, cold 20000
//   small_map count   -> "<op>.<size> <instructions> <branch misses>" per map, 1000 maps
//   -DCOUNT_ALLOC     -> "alloc.<size> <allocations> <bytes>" per map built, and its sizeof
//
// A hit or miss is four lookups in one map. "mix" draws each map's size from a geometric
// distribution with mean 5.
#include <ankerl/unordered_dense.h>
#ifndef DENSE
#    include <ankerl/small_map.h>
#endif
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <linux/perf_event.h>
#include <memory>
#include <new>
#include <string>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <vector>
#ifndef INLINE_N
#    define INLINE_N 4
#endif
#define NI __attribute__((noinline))
#ifdef COUNT_ALLOC
static std::size_t g_allocs = 0, g_bytes = 0;
void* operator new(std::size_t n) {
    ++g_allocs;
    g_bytes += n;
    return std::malloc(n);
}
void* operator new(std::size_t n, std::align_val_t a) {
    ++g_allocs;
    g_bytes += n;
    return std::aligned_alloc(static_cast<std::size_t>(a),
                              (n + static_cast<std::size_t>(a) - 1) / static_cast<std::size_t>(a) *
                                  static_cast<std::size_t>(a));
}
void operator delete(void* p) noexcept {
    std::free(p);
}
void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}
void operator delete(void* p, std::align_val_t) noexcept {
    std::free(p);
}
void operator delete(void* p, std::size_t, std::align_val_t) noexcept {
    std::free(p);
}
#endif
namespace {
struct rng {
    std::uint64_t s = 0x243f6a8885a308d3ULL;
    auto operator()() -> std::uint64_t {
        s ^= s << 13U;
        s ^= s >> 7U;
        s ^= s << 17U;
        return s;
    }
    auto below(std::uint32_t n) -> std::uint32_t {
        return static_cast<std::uint32_t>(((operator()() >> 32U) * n) >> 32U);
    }
};
#ifdef STRING_KEY
using key_type = std::string;
auto make_key(rng& r) -> key_type {
    auto s = std::string(8 + r() % 33, '\0');
    for (auto& c : s) {
        c = static_cast<char>('a' + r() % 26);
    }
    return s;
}
#else
using key_type = std::uint64_t;
auto make_key(rng& r) -> key_type {
    return r() * UINT64_C(0x9E3779B97F4A7C15);
}
#endif
#ifdef DENSE
using map_t = ankerl::unordered_dense::map<key_type, std::uint64_t>;
#else
using map_t = ankerl::unordered_dense::small_map<key_type, std::uint64_t, INLINE_N>;
#endif
constexpr std::size_t stride = 64; // keys per map: 32 to insert, 32 that miss
constexpr int lookups = 4;
struct data {
    std::vector<key_type> keys;
    std::vector<std::uint8_t> sizes;
    std::size_t maps;
    std::size_t entries;
};
auto make_data(std::size_t maps, unsigned size, rng& r) -> data {
    auto d = data{std::vector<key_type>(maps * stride), std::vector<std::uint8_t>(maps), maps, 0};
    for (auto& k : d.keys) {
        k = make_key(r);
    }
    for (auto& s : d.sizes) {
        if (size != 0) {
            s = static_cast<std::uint8_t>(size);
        } else {
            unsigned n = 1;
            while (n < 32 && r() % 5 != 0) {
                ++n;
            }
            s = static_cast<std::uint8_t>(n);
        } // mix: geometric, mean 5
        d.entries += s;
    }
    return d;
}
NI void do_build(data const& d, map_t* m) {
    for (std::size_t i = 0; i < d.maps; ++i) {
        auto const* k = &d.keys[i * stride];
        for (std::size_t j = 0; j < d.sizes[i]; ++j) {
            m[i].try_emplace(k[j], j);
        }
    }
}
NI auto do_hit(data const& d, map_t const* m, rng r) -> std::uint64_t {
    std::uint64_t a = 0;
    for (std::size_t i = 0; i < d.maps; ++i) {
        auto const* k = &d.keys[i * stride];
        for (int l = 0; l < lookups; ++l) {
            auto it = m[i].find(k[r.below(d.sizes[i])]);
            if (it != m[i].end()) {
                a += it->second + 1;
            }
        }
    }
    return a;
}
NI auto do_miss(data const& d, map_t const* m, rng r) -> std::uint64_t {
    std::uint64_t a = 0;
    for (std::size_t i = 0; i < d.maps; ++i) {
        auto const* k = &d.keys[i * stride + 32];
        for (int l = 0; l < lookups; ++l) {
            a += m[i].count(k[r.below(32)]);
        }
    }
    return a;
}
NI auto do_iter(data const& d, map_t const* m) -> std::uint64_t {
    std::uint64_t a = 0;
    for (std::size_t i = 0; i < d.maps; ++i) {
        for (auto const& e : m[i]) {
            a += e.second;
        }
    }
    return a;
}
NI void do_move(data const& d, map_t* from, map_t* to) {
    for (std::size_t i = 0; i < d.maps; ++i) {
        ::new (static_cast<void*>(to + i)) map_t(std::move(from[i]));
    }
}
NI void do_copy(data const& d, map_t const* from, map_t* to) {
    for (std::size_t i = 0; i < d.maps; ++i) {
        ::new (static_cast<void*>(to + i)) map_t(from[i]);
    }
}
NI auto do_erase(data const& d, map_t* m, rng r) -> std::uint64_t { // up to half of each map, random keys
    std::uint64_t a = 0;
    for (std::size_t i = 0; i < d.maps; ++i) {
        auto const* k = &d.keys[i * stride];
        for (unsigned j = 0; j < (d.sizes[i] + 1U) / 2; ++j) {
            a += m[i].erase(k[r.below(d.sizes[i])]);
        }
    }
    return a;
}
NI void do_destroy(map_t* m, std::size_t n) {
    std::destroy_n(m, n);
}

char const* const op_names[] = {"build", "hit", "miss", "iterate", "move", "copy", "erase", "destroy"};
constexpr int num_ops = 8;
struct sample {
    double v[2];
};
struct meter {
    int fd = -1, fd2 = -1;
    bool count;
    std::chrono::steady_clock::time_point t;
    std::uint64_t c0[2]{};
    explicit meter(bool c)
        : count(c) {
        if (!c) {
            return;
        }
        auto open = [](std::uint64_t cfg, int grp) {
            perf_event_attr a{};
            a.type = PERF_TYPE_HARDWARE;
            a.size = sizeof(a);
            a.config = cfg;
            a.exclude_kernel = 1;
            a.exclude_hv = 1;
            return static_cast<int>(syscall(SYS_perf_event_open, &a, 0, -1, grp, 0));
        };
        fd = open(PERF_COUNT_HW_INSTRUCTIONS, -1);
        fd2 = open(PERF_COUNT_HW_BRANCH_MISSES, fd);
        if (fd < 0 || fd2 < 0) {
            std::perror("perf_event_open");
            std::exit(3);
        }
    }
    static auto rd(int f) -> std::uint64_t {
        std::uint64_t v = 0;
        if (read(f, &v, sizeof(v)) != sizeof(v)) {
            std::exit(3);
        }
        return v;
    }
    void start() {
        if (count) {
            c0[0] = rd(fd);
            c0[1] = rd(fd2);
        } else {
            t = std::chrono::steady_clock::now();
        }
    }
    auto stop() -> sample {
        if (count) {
            auto a = rd(fd), b = rd(fd2);
            return {{static_cast<double>(a - c0[0]), static_cast<double>(b - c0[1])}};
        }
        return {{std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t).count(), 0}};
    }
};
auto raw(std::size_t n) -> map_t* {
    return static_cast<map_t*>(std::aligned_alloc(64, (n * sizeof(map_t) + 63) / 64 * 64));
}
volatile std::uint64_t g_sink;
void run(data const& d, int reps, meter& mt, char const* size, char const* set) {
    std::vector<sample> s[num_ops];
    auto *a = raw(d.maps), *b = raw(d.maps), *c = raw(d.maps);
    rng r;
    std::memset(static_cast<void*>(a), 0, d.maps * sizeof(map_t));
    std::memset(static_cast<void*>(b), 0, d.maps * sizeof(map_t));
    std::memset(static_cast<void*>(c), 0, d.maps * sizeof(map_t));
    for (int rep = 0; rep < reps + 2; ++rep) {
        for (std::size_t i = 0; i < d.maps; ++i) {
            ::new (static_cast<void*>(a + i)) map_t();
        }
        std::uint64_t sum = 0;
        sample x[num_ops];
        r();
        mt.start();
        do_build(d, a);
        x[0] = mt.stop();
        r();
        mt.start();
        auto h = do_hit(d, a, r);
        x[1] = mt.stop();
        r();
        mt.start();
        auto mi = do_miss(d, a, r);
        x[2] = mt.stop();
        mt.start();
        sum += do_iter(d, a);
        x[3] = mt.stop();
        mt.start();
        do_move(d, a, b);
        x[4] = mt.stop();
        do_destroy(a, d.maps);
        mt.start();
        do_copy(d, b, c);
        x[5] = mt.stop();
        r();
        mt.start();
        sum += do_erase(d, b, r);
        x[6] = mt.stop();
        mt.start();
        do_destroy(c, d.maps);
        x[7] = mt.stop();
        do_destroy(b, d.maps);
        if (h < d.maps * lookups || mi != 0) {
            std::printf("WRONG\n");
            std::exit(1);
        }
        g_sink = g_sink + sum + h;
        if (rep >= 2) {
            for (int o = 0; o < num_ops; ++o) {
                s[o].push_back(x[o]);
            }
        }
    }
    std::free(a);
    std::free(b);
    std::free(c);
    for (int o = 0; o < num_ops; ++o) {
        double med[2];
        for (int k = 0; k < 2; ++k) {
            std::vector<double> v;
            for (auto& e : s[o]) {
                v.push_back(e.v[k]);
            }
            std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(v.size() / 2), v.end());
            med[k] = v[v.size() / 2] / static_cast<double>(d.maps);
        }
        if (mt.count) {
            std::printf("%s.%s %.3f %.4f\n", op_names[o], size, med[0], med[1]);
        } else {
            std::printf("%s.%s.%s %.3f\n", op_names[o], size, set, med[0]);
        }
    }
}
} // namespace
int main(int argc, char** argv) {
    auto const mode = std::string(argc > 1 ? argv[1] : "time");
    unsigned const sizes[] = {1, 2, 4, 8, 16, 32, 0};
    rng r;
#ifdef COUNT_ALLOC
    std::printf("sizeof %zu\n", sizeof(map_t));
    for (unsigned n = 1; n <= 32; n = n < 6 ? n + 1 : n + n / 2) {
        std::vector<key_type> k;
        for (unsigned i = 0; i < n; ++i) {
            k.push_back(make_key(r));
        }
        auto a0 = g_allocs, b0 = g_bytes;
        std::size_t ka = 0, kb = 0;
        {
            std::vector<key_type> kc;
            kc.reserve(n);
            a0 = g_allocs;
            b0 = g_bytes;
            for (auto& x : k) {
                kc.push_back(x);
            }
            ka = g_allocs - a0;
            kb = g_bytes - b0;
        } // the keys' own
        a0 = g_allocs;
        b0 = g_bytes;
        map_t m;
        for (auto& x : k) {
            m.try_emplace(x, 1U);
        }
        std::printf("alloc.%u %zu %zu\n", n, g_allocs - a0 - ka, g_bytes - b0 - kb);
    }
    return 0;
#endif
    auto const count = mode == "count";
    auto mt = meter(count);
    for (auto n : sizes) {
        auto name = n == 0 ? std::string("mix") : std::to_string(n);
        {
            auto d = make_data(1000, n, r);
            run(d, count ? 21 : 201, mt, name.c_str(), "hot");
        }
        if (!count) {
            auto d = make_data(20000, n, r);
            run(d, 11, mt, name.c_str(), "cold");
        }
    }
}
