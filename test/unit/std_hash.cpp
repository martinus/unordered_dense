#include <ankerl/unordered_dense.h>

#include <app/doctest.h>

#include <cstddef> // for size_t
#include <cstdint> // for uint64_t
#include <memory>  // for unique_ptr
#include <string>  // for allocator, string, operator==
#include <utility> // for pair, move
#include <vector>  // for vector

namespace {

struct foo {
    uint64_t m_i;
};

} // namespace

template <>
struct std::hash<foo> {
    auto operator()(foo const& foo) const noexcept {
        return static_cast<size_t>(foo.m_i + 1);
    }
};

TEST_CASE("std_hash") {
    auto f = foo{12345};
    REQUIRE(std::hash<foo>{}(f) == 12346U);
    // unordered_dense::hash blows that up to 64bit!

    // Just wraps std::hash
    REQUIRE(ankerl::unordered_dense::hash<foo>{}(f) == UINT64_C(12346));
    REQUIRE(ankerl::unordered_dense::hash<uint64_t>{}(12346U) == UINT64_C(0x3F645BE4CE24110C));
}

// A std::hash that is marked avalanching, for the types this library has a hash of its own for. Both
// used to match, and the map did not compile. For an enum the marked one is taken.
namespace {

enum class marked_enum { a, b };

struct marked_key {
    int value;
};

template <typename T>
struct my_box {
    T value;
};

} // namespace

template <>
struct std::hash<marked_enum> {
    using is_avalanching = void;
    auto operator()(marked_enum /*e*/) const noexcept -> size_t {
        return 1;
    }
};

template <>
struct std::hash<marked_key*> {
    using is_avalanching = void;
    auto operator()(marked_key* /*p*/) const noexcept -> size_t {
        return 2;
    }
};

template <>
struct std::hash<std::pair<marked_key*, int>> {
    using is_avalanching = void;
    auto operator()(std::pair<marked_key*, int> const& /*p*/) const noexcept -> size_t {
        return 3;
    }
};

// A partial specialization of a user's own still wins over the one for every unique_ptr or pair.
template <typename T>
struct ankerl::unordered_dense::hash<std::unique_ptr<my_box<T>>> {
    using is_avalanching = void;
    auto operator()(std::unique_ptr<my_box<T>> const& /*p*/) const noexcept -> uint64_t {
        return 4;
    }
};

template <typename T>
struct ankerl::unordered_dense::hash<std::pair<my_box<T>, int>> {
    using is_avalanching = void;
    auto operator()(std::pair<my_box<T>, int> const& /*p*/) const noexcept -> uint64_t {
        return 5;
    }
};

TEST_CASE("std_hash_marked_avalanching") {
    REQUIRE(ankerl::unordered_dense::hash<marked_enum>{}(marked_enum::b) == 1U);
    REQUIRE(ankerl::unordered_dense::hash<marked_key*>{}(nullptr) == ankerl::unordered_dense::hash<int*>{}(nullptr));
    REQUIRE(ankerl::unordered_dense::hash<std::pair<marked_key*, int>>{}({nullptr, 1}) ==
            ankerl::unordered_dense::hash<std::pair<int*, int>>{}({nullptr, 1}));
    REQUIRE(ankerl::unordered_dense::hash<std::unique_ptr<my_box<int>>>{}(nullptr) == 4U);
    REQUIRE(ankerl::unordered_dense::hash<std::pair<my_box<int>, int>>{}({my_box<int>{1}, 1}) == 5U);
    static_assert(ankerl::unordered_dense::hash_is_avalanching_v<ankerl::unordered_dense::hash<marked_enum>>);

    auto map = ankerl::unordered_dense::map<marked_enum, int>();
    map[marked_enum::a] = 1;
    map[marked_enum::b] = 2;
    REQUIRE(map.at(marked_enum::a) == 1);
}
