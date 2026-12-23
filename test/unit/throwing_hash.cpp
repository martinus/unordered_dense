#include <ankerl/unordered_dense.h>

#include <app/doctest.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <stdexcept>
#include <string>
#include <utility>

// A hash or a key comparison that throws, at every call of every operation that makes one. The map has
// to stay usable: every element it counts can be found, by its key and once, and an operation that
// takes nothing out loses nothing.
namespace {

// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables)
int g_calls_until_throw = -1;
// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables)
bool g_keeps_throwing = false;

void count_down_and_throw() {
    if (g_calls_until_throw > 0) {
        --g_calls_until_throw;
    } else if (g_calls_until_throw == 0) {
        if (!g_keeps_throwing) {
            g_calls_until_throw = -1;
        }
        throw std::runtime_error("throwing_hash");
    }
}

struct countdown_hash {
    auto operator()(std::string const& key) const -> std::uint64_t {
        count_down_and_throw();
        return ankerl::unordered_dense::hash<std::string>{}(key);
    }
};

// Every key wants the last group, so most elements sit past it and are found only with the right mask.
struct crowded_countdown_hash {
    using is_avalanching = void;

    auto operator()(std::string const& key) const -> std::uint64_t {
        return countdown_hash{}(key) | (UINT64_C(0xffff) << 48U);
    }
};

struct countdown_equal {
    auto operator()(std::string const& a, std::string const& b) const -> bool {
        count_down_and_throw();
        return a == b;
    }
};

using hash_map = ankerl::unordered_dense::map<std::string, int, countdown_hash>;
using crowded_map = ankerl::unordered_dense::map<std::string, int, crowded_countdown_hash>;
using hash_segmented_map = ankerl::unordered_dense::segmented_map<std::string, int, countdown_hash>;
using equal_map = ankerl::unordered_dense::map<std::string, int, ankerl::unordered_dense::hash<std::string>, countdown_equal>;

auto throwing_hash_key(int i) -> std::string {
    return "a key longer than any small buffer " + std::to_string(i);
}

template <typename Map>
auto filled_strings(int first, int last) -> Map {
    auto map = Map();
    for (int i = first; i < last; ++i) {
        map.try_emplace(throwing_hash_key(i), i);
    }
    return map;
}

template <typename Map>
void require_usable_map(Map& map) {
    auto found = std::size_t{0};
    for (int i = 0; i < 300; ++i) {
        auto const it = map.find(throwing_hash_key(i));
        if (it != map.end()) {
            REQUIRE(it->second == i);
            ++found;
        }
    }
    REQUIRE(map.size() == found);
    // and an insert and an erase still work
    auto const before = map.size();
    REQUIRE(map.try_emplace(throwing_hash_key(1000), 1000).second);
    REQUIRE(map.erase(throwing_hash_key(1000)) == 1);
    REQUIRE(map.size() == before);
}

// Runs op(map) on a map with the keys [0, size), throwing at every call in turn. taken is how many
// elements op may take out of it.
template <typename Map, typename Op>
void at_every_call(int size, std::size_t taken, Op op) {
    auto throws = 0;
    for (int call = 0;; ++call) {
        REQUIRE(call < 5000);
        auto map = filled_strings<Map>(0, size);
        auto threw = false;
        g_calls_until_throw = call;
        try {
            op(map);
        } catch (std::runtime_error const&) {
            threw = true;
        }
        g_calls_until_throw = -1;
        CAPTURE(size);
        CAPTURE(call);
        require_usable_map(map);
        if (!threw) {
            break;
        }
        ++throws;
        REQUIRE(map.size() + taken >= static_cast<std::size_t>(size));
    }
    REQUIRE(throws > 0);
}

template <typename Map>
void throw_at_every_call_of_all() {
    // the second one is a size at which one more element makes the index grow
    auto const full = [] {
        auto map = filled_strings<Map>(0, 20);
        auto const buckets = map.bucket_count();
        auto n = 20;
        while (map.bucket_count() == buckets) {
            map.try_emplace(throwing_hash_key(n), n);
            ++n;
        }
        return n - 1;
    }();
    REQUIRE(full < 200);
    for (int size : {5, full}) {
        at_every_call<Map>(size, 0, [&](Map& map) {
            map[throwing_hash_key(size)] = size;
        });
        at_every_call<Map>(size, 0, [&](Map& map) {
            map.emplace(throwing_hash_key(size).c_str(), size); // not a key yet: the element is made first
        });
        at_every_call<Map>(size, 0, [&](Map& map) {
            map.emplace(throwing_hash_key(1).c_str(), 1); // there already
        });
        at_every_call<Map>(size, 0, [&](Map& map) {
            auto const more = {typename Map::value_type(throwing_hash_key(1), 1),
                               typename Map::value_type(throwing_hash_key(size), size)};
            map.insert(more.begin(), more.end());
        });
        at_every_call<Map>(size, 1, [&](Map& map) {
            map.erase(throwing_hash_key(1));
        });
        at_every_call<Map>(size, 1, [&](Map& map) {
            map.erase(throwing_hash_key(size - 1)); // the last one
        });
        at_every_call<Map>(size, 1, [&](Map& map) {
            map.extract(throwing_hash_key(1)); // no REQUIRE around it, which would catch the exception
        });
        at_every_call<Map>(size, static_cast<std::size_t>(size), [&](Map& map) {
            auto other = filled_strings<Map>(size, size + 3);
            auto values = other.values();
            map.replace(std::move(values));
        });
    }
}

} // namespace

TEST_CASE("throwing_hash_and_compare") {
    SUBCASE("hash, map") {
        throw_at_every_call_of_all<hash_map>();
    }
    SUBCASE("hash, all keys in one group") {
        throw_at_every_call_of_all<crowded_map>();
    }
    SUBCASE("hash, segmented map") {
        throw_at_every_call_of_all<hash_segmented_map>();
    }
    SUBCASE("compare") {
        // an absent key is compared only where a fingerprint collides, so only the hits throw
        at_every_call<equal_map>(20, 0, [](equal_map& map) {
            map.emplace(throwing_hash_key(1).c_str(), 1);
        });
        at_every_call<equal_map>(20, 1, [](equal_map& map) {
            map.erase(throwing_hash_key(1));
        });
    }
}

TEST_CASE("throwing_hash_erase_by_iterator_and_range") {
    at_every_call<hash_map>(20, 1, [](hash_map& map) {
        map.erase(map.begin());
    });
    at_every_call<hash_map>(20, 1, [](hash_map& map) {
        map.extract(map.begin());
    });
    at_every_call<hash_map>(20, 7, [](hash_map& map) {
        map.erase(map.begin() + 3, map.begin() + 10);
    });
    at_every_call<hash_map>(20, 10, [](hash_map& map) {
        std::erase_if(map, [](auto const& entry) {
            return entry.second % 2 == 0;
        });
    });
    at_every_call<hash_segmented_map>(20, 1, [](hash_segmented_map& map) {
        map.erase(map.begin());
    });
}

// Growing the index by hand, to another size and to the same one.
TEST_CASE("throwing_hash_reserve_and_rehash") {
    at_every_call<hash_map>(30, 0, [](hash_map& map) {
        map.reserve(1000);
    });
    at_every_call<hash_map>(30, 0, [](hash_map& map) {
        map.rehash(1000);
    });
    at_every_call<hash_map>(30, 0, [](hash_map& map) {
        map.rehash(0);
    });
    at_every_call<hash_segmented_map>(30, 0, [](hash_segmented_map& map) {
        map.rehash(0);
    });
}

namespace {

// What is in neither map afterwards is lost: the source keeps everything that was not taken yet, also
// when the hash goes on throwing.
template <typename Target, typename Source>
void merge_throwing_at_every_call(bool keeps_throwing) {
    auto throws = 0;
    for (int call = 0;; ++call) {
        REQUIRE(call < 5000);
        auto target = filled_strings<Target>(0, 40);
        // the keys [20, 120), those that stay behind in between those that are taken
        auto source = Source();
        for (int i = 0; i < 100; ++i) {
            auto const k = 20 + i * 37 % 100;
            source.try_emplace(throwing_hash_key(k), k);
        }
        auto threw = false;
        g_calls_until_throw = call;
        g_keeps_throwing = keeps_throwing;
        try {
            target.merge(source);
        } catch (std::runtime_error const&) {
            threw = true;
        }
        g_calls_until_throw = -1;
        g_keeps_throwing = false;
        CAPTURE(call);
        require_usable_map(target);
        require_usable_map(source);
        REQUIRE(target.size() >= 40);
        REQUIRE(target.size() + source.size() == 140);
        if (!threw) {
            REQUIRE(target.size() == 120);
            REQUIRE(source.size() == 20);
            break;
        }
        ++throws;
    }
    REQUIRE(throws > 0);
}

} // namespace

TEST_CASE("throwing_hash_merge") {
    using nothrow_map = ankerl::unordered_dense::map<std::string, int>;
    for (bool const keeps_throwing : {false, true}) {
        CAPTURE(keeps_throwing);
        merge_throwing_at_every_call<hash_map, hash_map>(keeps_throwing);
        merge_throwing_at_every_call<crowded_map, crowded_map>(keeps_throwing);
        merge_throwing_at_every_call<hash_map, crowded_map>(keeps_throwing);
        merge_throwing_at_every_call<hash_segmented_map, hash_segmented_map>(keeps_throwing);
        // only one of the two hashes throws
        merge_throwing_at_every_call<hash_map, nothrow_map>(keeps_throwing);
        merge_throwing_at_every_call<nothrow_map, hash_map>(keeps_throwing);
    }
}
