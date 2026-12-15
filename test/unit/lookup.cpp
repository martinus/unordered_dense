#include <ankerl/unordered_dense.h>

#include <app/doctest.h>
#include <app/hashers.h>

#include <functional>  // for equal_to
#include <optional>    // for optional
#include <string>      // for string, to_string
#include <string_view> // for string_view
#include <type_traits> // for is_same_v
#include <utility>     // for as_const, declval

// Issue #409: P3091's lookup(key), compiled where the library has std::optional<T&>. The reads a
// map_view has, lookup among them, are checked in app/view_reads.h.

#if ANKERL_UNORDERED_DENSE_HAS_LOOKUP

namespace {

template <class Table>
using detect_lookup = decltype(std::declval<Table&>().lookup(std::declval<typename Table::key_type const&>()));

// The case the paper is about: operator[] does not compile for it, and at() throws.
struct no_default {
    explicit no_default(int v)
        : val(v) {}
    int val;
};

} // namespace

static_assert(!ankerl::unordered_dense::detail::is_detected_v<detect_lookup, ankerl::unordered_dense::set<int>>,
              "lookup is for maps only, as in P3091");
static_assert(!ankerl::unordered_dense::detail::is_detected_v<detect_lookup, ankerl::unordered_dense::set_view<int>>);

// a view is read only, so even a non-const one hands out const references
static_assert(std::is_same_v<detect_lookup<ankerl::unordered_dense::map_view<int, int>>, std::optional<int const&>>);

TEST_CASE_MAP("lookup", int, int) {
    auto map = map_t();
    auto const& cmap = map;
    static_assert(std::is_same_v<decltype(map.lookup(1)), std::optional<int&>>);
    static_assert(std::is_same_v<decltype(cmap.lookup(1)), std::optional<int const&>>);

    // the empty table reads the shared sentinel index, and looking up inserts nothing
    REQUIRE_FALSE(map.lookup(1).has_value());
    REQUIRE_FALSE(cmap.lookup(1).has_value());
    REQUIRE(map.empty());

    // enough entries to grow several times and to put keys past their home group
    for (int i = 0; i < 2000; ++i) {
        map[i] = i * 10;
    }
    for (int i = 0; i < 2100; ++i) {
        auto const found = map.lookup(i);
        REQUIRE(found.has_value() == (i < 2000));
        if (found) {
            REQUIRE(&*found == &map.find(i)->second);
        }
        REQUIRE(cmap.lookup(i).value_or(-1) == (i < 2000 ? i * 10 : -1));
    }
    REQUIRE(map.size() == 2000);

    // the reference is into the map
    *map.lookup(7) = 77;
    REQUIRE(map.at(7) == 77);

    // an erase moves the last value into the hole: lookup finds both where they are now
    auto const last = map.values().back().first;
    map.erase(7);
    REQUIRE_FALSE(map.lookup(7).has_value());
    REQUIRE(&*map.lookup(last) == &map.find(last)->second);
    REQUIRE(*map.lookup(last) == last * 10);
}

TEST_CASE_MAP("lookup_mapped_type_without_default_constructor", int, no_default) {
    auto map = map_t();
    map.try_emplace(1, 11);
    REQUIRE(map.lookup(1)->val == 11);
    REQUIRE(std::as_const(map).lookup(2).value_or(no_default{-1}).val == -1);
    map.lookup(1)->val = 12;
    REQUIRE(map.at(1).val == 12);
}

TEST_CASE_MAP("lookup_precomputed_hash", std::string, int) {
    auto map = map_t();
    for (int i = 0; i < 300; ++i) {
        map[std::to_string(i)] = i;
    }
    auto const key0 = std::string();
    static_assert(std::is_same_v<decltype(map.lookup(key0, map.hash_for(key0))), std::optional<int&>>);
    static_assert(std::is_same_v<decltype(std::as_const(map).lookup(key0, map.hash_for(key0))), std::optional<int const&>>);
    for (int i = 0; i < 320; ++i) {
        auto const key = std::to_string(i);
        auto const hash = map.hash_for(key);
        REQUIRE(std::as_const(map).lookup(key, hash).value_or(-1) == (i < 300 ? i : -1));
        if (i < 300) {
            REQUIRE(&*map.lookup(key, hash) == &map.find(key)->second);
        } else {
            REQUIRE_FALSE(map.lookup(key, hash).has_value());
        }
    }
}

TEST_CASE_MAP("lookup_transparent", std::string, int, test::transparent_hash, std::equal_to<>) {
    auto map = map_t();
    map["hello"] = 1;
    map["world"] = 2;

    auto const hello = std::string_view("hello");
    auto const absent = std::string_view("absent");
    static_assert(std::is_same_v<decltype(map.lookup(hello)), std::optional<int&>>);
    static_assert(std::is_same_v<decltype(std::as_const(map).lookup(hello)), std::optional<int const&>>);

    REQUIRE(&*map.lookup(hello) == &map.find(hello)->second);
    REQUIRE(*std::as_const(map).lookup(hello) == 1);
    REQUIRE_FALSE(map.lookup(absent).has_value());
    REQUIRE_FALSE(std::as_const(map).lookup(absent).has_value());

    auto const hash = map.hash_for(hello);
    static_assert(std::is_same_v<decltype(map.lookup(hello, hash)), std::optional<int&>>);
    static_assert(std::is_same_v<decltype(std::as_const(map).lookup(hello, hash)), std::optional<int const&>>);
    REQUIRE(&*map.lookup(hello, hash) == &map.find(hello)->second);
    REQUIRE(*std::as_const(map).lookup(hello, hash) == 1);
    REQUIRE_FALSE(map.lookup(absent, map.hash_for(absent)).has_value());
    REQUIRE_FALSE(std::as_const(map).lookup(absent, map.hash_for(absent)).has_value());
}

#elif defined(ANKERL_UNORDERED_DENSE_TEST_REQUIRE_LOOKUP)
#    error "this build is there to test lookup(), and its standard library has no std::optional<T&>"
#endif
