#include <ankerl/unordered_dense.h>

#include <app/doctest.h>

#include <cstdint>
#include <deque>
#include <functional>
#include <stdexcept>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>

namespace {

// A hasher that is fine to copy but whose move operations can throw. Everything else about the map stays the default,
// so any potentially-throwing operation the map reports has to come from here.
struct throwing_hash {
    using is_avalanching = void;

    throwing_hash() = default;
    throwing_hash(throwing_hash const&) = default;
    throwing_hash(throwing_hash&& /*other*/) noexcept(false) {} // NOLINT(performance-noexcept-move-constructor)
    auto operator=(throwing_hash const&) -> throwing_hash& = default;
    // NOLINTNEXTLINE(performance-noexcept-move-constructor)
    auto operator=(throwing_hash&& /*other*/) noexcept(false) -> throwing_hash& {
        return *this;
    }
    ~throwing_hash() = default;

    auto operator()(int x) const -> std::uint64_t {
        return static_cast<std::uint64_t>(x);
    }
};

using plain_map = ankerl::unordered_dense::map<int, int>;
using throwing_map = ankerl::unordered_dense::map<int, int, throwing_hash>;

// The everyday map keeps the strong guarantees callers rely on: std::vector<map> has to move its elements on growth
// rather than copy them, and that only happens when the move assignment is noexcept.
static_assert(std::is_nothrow_move_assignable_v<plain_map>);
static_assert(noexcept(std::declval<plain_map&>().swap(std::declval<plain_map&>())));

// ...and a map whose hasher can throw has to say so. These were both noexcept(true) regardless, because the condition
// sat inside another noexcept(), which only ever asks whether evaluating a bool can throw.
static_assert(!std::is_nothrow_move_assignable_v<throwing_hash>);
static_assert(!std::is_nothrow_move_assignable_v<throwing_map>);
static_assert(!std::is_nothrow_swappable_v<throwing_hash>);
static_assert(!noexcept(std::declval<throwing_map&>().swap(std::declval<throwing_map&>())));

// A pair and a tuple hash as their elements do, so they throw as their elements do.
struct key_with_throwing_hash {
    int m_value = 0;
    auto operator==(key_with_throwing_hash const& other) const noexcept -> bool {
        return m_value == other.m_value;
    }
};

// Can only be copied, as a hash with a table in it, and its copy throws when told to.
struct copy_only_hash {
    static inline bool s_armed = false; // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)

    copy_only_hash() = default;
    copy_only_hash(copy_only_hash const& /*other*/) {
        if (s_armed) {
            throw std::runtime_error("copy_only_hash");
        }
    }
    auto operator=(copy_only_hash const&) -> copy_only_hash& = default;
    ~copy_only_hash() = default;

    auto operator()(int x) const noexcept -> std::uint64_t {
        return ankerl::unordered_dense::hash<int>{}(x);
    }
};

using pairs = std::deque<std::pair<int, int>>;
using map_on_deque = ankerl::unordered_dense::map<int, int, ankerl::unordered_dense::hash<int>, std::equal_to<int>, pairs>;
using map_with_copy_only_hash = ankerl::unordered_dense::map<int, int, copy_only_hash>;

static_assert(std::is_nothrow_move_constructible_v<plain_map>);
static_assert(std::is_nothrow_move_constructible_v<ankerl::unordered_dense::segmented_map<std::string, int>>);
static_assert(std::is_nothrow_move_constructible_v<map_on_deque> == std::is_nothrow_move_constructible_v<pairs>);
static_assert(!std::is_nothrow_move_constructible_v<map_with_copy_only_hash>);

} // namespace

template <>
struct ankerl::unordered_dense::hash<key_with_throwing_hash> {
    auto operator()(key_with_throwing_hash const& key) const -> std::uint64_t {
        if (key.m_value == 7) {
            throw std::runtime_error("key_with_throwing_hash");
        }
        return ankerl::unordered_dense::hash<int>{}(key.m_value);
    }
};

// Both said noexcept whatever they were made of, and terminated.
TEST_CASE("noexcept_of_pair_and_tuple_hash") {
    using ankerl::unordered_dense::hash;
    using good_pair = std::pair<std::string, int>;
    using good_tuple = std::tuple<std::string, int, good_pair>;
    using bad_pair = std::pair<int, key_with_throwing_hash>;
    using bad_tuple = std::tuple<int, bad_pair, std::string>;
    static_assert(noexcept(hash<good_pair>{}(std::declval<good_pair const&>())));
    static_assert(noexcept(hash<good_tuple>{}(std::declval<good_tuple const&>())));
    static_assert(noexcept(hash<std::tuple<>>{}(std::declval<std::tuple<> const&>())));
    static_assert(!noexcept(hash<bad_pair>{}(std::declval<bad_pair const&>())));
    static_assert(!noexcept(hash<bad_tuple>{}(std::declval<bad_tuple const&>())));

    auto pair_map = ankerl::unordered_dense::map<bad_pair, int>();
    pair_map[bad_pair(1, {1})] = 1;
    REQUIRE_THROWS_AS(pair_map[bad_pair(1, {7})], std::runtime_error);
    REQUIRE(pair_map.size() == 1);
    auto tuple_set = ankerl::unordered_dense::set<bad_tuple>();
    REQUIRE_THROWS_AS(tuple_set.emplace(1, bad_pair(1, {7}), "x"), std::runtime_error);
    REQUIRE(tuple_set.empty());
}

// view() copies the hash, and was noexcept whatever the hash said: std::terminate
TEST_CASE("view_with_a_hash_that_throws") {
    static_assert(noexcept(std::declval<plain_map const&>().view()));
    static_assert(!noexcept(std::declval<map_with_copy_only_hash const&>().view()));
    auto const map = map_with_copy_only_hash();
    copy_only_hash::s_armed = true;
    REQUIRE_THROWS_AS((void)map.view(), std::runtime_error);
    copy_only_hash::s_armed = false;
}

TEST_CASE("move_construction_with_a_hash_that_throws") {
    auto source = map_with_copy_only_hash();
    for (int i = 0; i < 1000; ++i) {
        source[i] = i;
    }
    copy_only_hash::s_armed = true;
    REQUIRE_THROWS_AS(map_with_copy_only_hash(std::move(source)), std::runtime_error);
    copy_only_hash::s_armed = false;

    // The elements had moved by then. What is left is empty and usable.
    REQUIRE(source.empty()); // NOLINT(bugprone-use-after-move,hicpp-invalid-access-moved)
    for (int i = 0; i < 1000; ++i) {
        REQUIRE(source.find(i) == source.end());
    }
    source[3] = 4;
    REQUIRE(source.at(3) == 4);
    REQUIRE(source.size() == 1);
}

// The static_asserts above are the test; this only makes the translation unit do something at runtime, and checks that
// a map with such a hasher is otherwise perfectly usable.
TEST_CASE("noexcept_contract") {
    auto a = throwing_map();
    for (int i = 0; i < 100; ++i) {
        a[i] = i;
    }

    auto b = throwing_map();
    a.swap(b);
    REQUIRE(a.empty());
    REQUIRE(b.size() == 100U);

    auto c = std::move(b);
    REQUIRE(c.size() == 100U);
    REQUIRE(c.find(42) != c.end());
}
