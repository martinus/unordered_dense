#include <ankerl/realloc_vector.h>
#include <ankerl/unordered_dense.h>

#include <app/doctest.h>

#include <cstddef> // for size_t
#include <cstdint> // for uint64_t
#include <iterator>
#include <memory> // for unique_ptr
#include <sstream>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility> // for pair, move
#include <vector>

// The container on its own: which types it relocates, both growth paths, the guarantees it shares
// with std::vector, and the map on top of it through the public aliases. Every TEST_CASE_MAP and
// TEST_CASE_SET also runs on it (test/app/doctest.h), which is where the map's own behaviour is
// covered; counter::obj points into itself, so those tests also catch a relocation of a type that
// is not relocatable.
namespace {

namespace ud = ankerl::unordered_dense;

using rv_pair_u64 = std::pair<std::uint64_t, std::uint64_t>;

// The point of the trait: a pair of trivially copyable members is relocatable although it is not
// trivially copyable, because its assignment operators are user-provided.
static_assert(ud::is_trivially_relocatable_v<rv_pair_u64>);
#if !defined(_MSC_VER)
// libstdc++ and libc++ write the pair's assignment themselves; MSVC's deletes its copy assignment,
// which leaves its pair trivially copyable.
static_assert(!std::is_trivially_copyable_v<rv_pair_u64>);
#endif
static_assert(ud::is_trivially_relocatable_v<std::uint64_t>);
static_assert(ud::is_trivially_relocatable_v<std::pair<int, double>>);
static_assert(!ud::is_trivially_relocatable_v<std::string>);
static_assert(!ud::is_trivially_relocatable_v<std::pair<std::string, int>>);
static_assert(!ud::is_trivially_relocatable_v<std::unique_ptr<int>>);
static_assert(!ud::is_trivially_relocatable_v<counter::obj>);

static_assert(std::is_nothrow_move_constructible_v<ud::realloc_vector<std::string>>);
static_assert(std::is_nothrow_move_assignable_v<ud::realloc_vector<std::string>>);
static_assert(std::is_nothrow_swappable_v<ud::realloc_vector<std::string>>);

using rv_map_t = ud::realloc_map<std::uint64_t, std::uint64_t>;
using rv_set_t = ud::realloc_set<std::uint64_t>;
static_assert(std::is_same_v<rv_map_t::value_container_type, ud::realloc_vector<rv_pair_u64>>);
static_assert(std::is_same_v<rv_set_t::value_container_type, ud::realloc_vector<std::uint64_t>>);
static_assert(std::is_same_v<rv_map_t::iterator, rv_pair_u64*>);
static_assert(std::is_nothrow_move_constructible_v<rv_map_t>);
static_assert(std::is_nothrow_move_assignable_v<rv_map_t>);

// Holds a std::unique_ptr, so its move constructor and destructor are not trivial, and is
// declared relocatable below: a unique_ptr does not point into itself. Counts the live objects so
// that a relocation that ran a destructor too many or too few shows up.
struct rv_owner {
    static inline int live = 0;
    std::unique_ptr<int> p;

    explicit rv_owner(int v)
        : p(std::make_unique<int>(v)) {
        ++live;
    }
    rv_owner(rv_owner&& other) noexcept
        : p(std::move(other.p)) {
        ++live;
    }
    rv_owner(rv_owner const&) = delete;
    auto operator=(rv_owner&&) noexcept -> rv_owner& = default; // the map's erase moves the last value into the hole
    auto operator=(rv_owner const&) -> rv_owner& = delete;
    ~rv_owner() {
        --live;
    }
};

} // namespace

template <>
struct ankerl::unordered_dense::is_trivially_relocatable<rv_owner> : std::true_type {};

namespace {

static_assert(ud::is_trivially_relocatable_v<rv_owner>);
// The pair a realloc_map stores is relocatable when both its members are, so the specialization
// above reaches the map.
static_assert(ud::is_trivially_relocatable_v<std::pair<std::uint64_t, rv_owner>>);
static_assert(!ud::is_trivially_relocatable_v<std::pair<std::uint64_t, std::string>>);

// Named with itself incomplete, as a std::vector can be.
struct rv_node {
    ud::realloc_vector<rv_node> children;
    int value = 0;
};

#if ANKERL_UNORDERED_DENSE_HAS_EXCEPTIONS()

// Not relocatable, with a move that may throw and a copy that throws on request, so that the
// fallback path copies (move_if_noexcept) and can be made to fail at any element.
struct rv_throwing_copy {
    static inline int live = 0;
    static inline int copies_until_throw = -1;
    int value;

    explicit rv_throwing_copy(int v)
        : value(v) {
        ++live;
    }
    rv_throwing_copy(rv_throwing_copy const& other)
        : value(other.value) {
        if (copies_until_throw >= 0 && copies_until_throw-- == 0) {
            throw std::runtime_error("copy");
        }
        ++live;
    }
    // NOLINTNEXTLINE(performance-noexcept-move-constructor,hicpp-noexcept-move,bugprone-exception-escape)
    rv_throwing_copy(rv_throwing_copy&& other) noexcept(false)
        : value(other.value) {
        ++live;
    }
    auto operator=(rv_throwing_copy const&) -> rv_throwing_copy& = default;
    // NOLINTNEXTLINE(performance-noexcept-move-constructor,hicpp-noexcept-move)
    auto operator=(rv_throwing_copy&&) noexcept(false) -> rv_throwing_copy& = default;
    ~rv_throwing_copy() {
        --live;
    }
};

static_assert(!ud::is_trivially_relocatable_v<rv_throwing_copy>);

// Relocatable, and its constructor from an int throws for a negative one.
struct rv_checked {
    std::uint64_t value;
    explicit rv_checked(int v)
        : value(static_cast<std::uint64_t>(v)) {
        if (v < 0) {
            throw std::invalid_argument("negative");
        }
    }
};

static_assert(ud::is_trivially_relocatable_v<rv_checked>);

#endif

// One that cannot be reached by a forward iterator, for the append that cannot reserve first.
auto rv_numbers_stream() -> std::istringstream {
    return std::istringstream("1 2 3 4 5 6 7 8 9 10");
}

} // namespace

TEST_CASE("realloc_vector_grows_by_realloc") {
    auto v = ud::realloc_vector<rv_pair_u64>();
    REQUIRE(v.empty());
    REQUIRE(v.capacity() == 0);
    REQUIRE(v.data() == nullptr);
    // 300000 pairs are 4.8 MB, past glibc's mmap threshold, so the late doublings go through mremap.
    constexpr auto n = std::uint64_t{300000};
    auto last_capacity = std::size_t{0};
    for (std::uint64_t i = 0; i < n; ++i) {
        v.emplace_back(i, i * 3);
        REQUIRE(v.capacity() >= v.size());
        if (v.capacity() != last_capacity) {
            REQUIRE((last_capacity == 0 ? v.capacity() == 1 : v.capacity() == last_capacity * 2));
            last_capacity = v.capacity();
        }
    }
    REQUIRE(v.size() == n);
    for (std::uint64_t i = 0; i < n; ++i) {
        REQUIRE(v[static_cast<std::size_t>(i)].first == i);
        REQUIRE(v[static_cast<std::size_t>(i)].second == i * 3);
    }
    REQUIRE(v.front().first == 0);
    REQUIRE(v.back().first == n - 1);
    REQUIRE(static_cast<std::size_t>(std::distance(v.begin(), v.end())) == n);
}

TEST_CASE("realloc_vector_grows_by_moving") {
    auto v = ud::realloc_vector<std::string>();
    for (int i = 0; i < 1000; ++i) {
        // long enough to be on the heap, so a missed move or a double destroy shows under ASan
        v.push_back(std::string(40, 'a') + std::to_string(i));
    }
    REQUIRE(v.size() == 1000);
    for (int i = 0; i < 1000; ++i) {
        REQUIRE(v[static_cast<std::size_t>(i)] == std::string(40, 'a') + std::to_string(i));
    }
}

TEST_CASE("realloc_vector_counts_constructions_and_destructions") {
    auto counts = counter();
    INFO(counts);
    {
        auto v = ud::realloc_vector<counter::obj>();
        for (std::size_t i = 0; i < 100; ++i) {
            v.emplace_back(i, counts);
        }
        for (std::size_t i = 0; i < 100; ++i) {
            REQUIRE(v[i].get() == i);
        }
        // counter::obj's move is noexcept, so growth moves and never copies
        REQUIRE(counts.copy_ctor() == 0);
        REQUIRE(counts.move_ctor() > 0);

        // reserve and shrink_to_fit move without a new element, and pop_back destroys one
        v.reserve(1000);
        REQUIRE(v.capacity() == 1000);
        for (int i = 0; i < 10; ++i) {
            v.pop_back();
        }
        v.shrink_to_fit();
        REQUIRE(v.capacity() == 90);
        REQUIRE(v.back().get() == 89);
        REQUIRE(counts.ctor() + counts.move_ctor() - counts.dtor() == 90);
    }
    REQUIRE(counts.ctor() + counts.copy_ctor() + counts.move_ctor() + counts.default_ctor() == counts.dtor());
}

TEST_CASE("realloc_vector_relocates_a_declared_type") {
    REQUIRE(rv_owner::live == 0);
    {
        auto v = ud::realloc_vector<rv_owner>();
        for (int i = 0; i < 1000; ++i) {
            v.emplace_back(i);
        }
        // relocation by realloc runs no constructor and no destructor, and the temporary each
        // doubling makes is gone again
        REQUIRE(rv_owner::live == 1000);
        for (int i = 0; i < 1000; ++i) {
            REQUIRE(*v[static_cast<std::size_t>(i)].p == i);
        }
    }
    REQUIRE(rv_owner::live == 0);
}

TEST_CASE("realloc_vector_emplace_back_from_its_own_element") {
    // The argument refers into the block that the growth moves. For the relocating path that block
    // is freed by realloc, so a missing temporary is a use after free that ASan reports.
    auto v = ud::realloc_vector<rv_pair_u64>();
    v.emplace_back(7, 8);
    auto growths = 0;
    for (int i = 0; i < 200; ++i) {
        growths += v.size() == v.capacity() ? 1 : 0;
        v.emplace_back(v[0]);
    }
    REQUIRE(growths == 8); // 1 -> 2 -> ... -> 256
    for (auto const& p : v) {
        REQUIRE(p == rv_pair_u64(7, 8));
    }

    auto s = ud::realloc_vector<std::string>();
    s.push_back(std::string(50, 'x'));
    for (int i = 0; i < 20; ++i) {
        s.push_back(s.back());
    }
    for (auto const& str : s) {
        REQUIRE(str == std::string(50, 'x'));
    }
}

TEST_CASE("realloc_vector_reserve_shrink_clear_pop") {
    auto v = ud::realloc_vector<rv_pair_u64>();
    v.reserve(100);
    REQUIRE(v.capacity() == 100);
    REQUIRE(v.empty());
    v.reserve(10);
    REQUIRE(v.capacity() == 100);
    for (std::uint64_t i = 0; i < 30; ++i) {
        v.push_back({i, i});
    }
    v.shrink_to_fit();
    REQUIRE(v.capacity() == 30);
    REQUIRE(v.size() == 30);
    REQUIRE(v[29].first == 29);
    v.pop_back();
    REQUIRE(v.size() == 29);
    REQUIRE(v.back().first == 28);
    v.clear();
    REQUIRE(v.empty());
    REQUIRE(v.capacity() == 30);
    v.shrink_to_fit();
    REQUIRE(v.capacity() == 0);
    REQUIRE(v.data() == nullptr);
    v.push_back({1, 2});
    REQUIRE(v.size() == 1);

    auto s = ud::realloc_vector<std::string>();
    for (int i = 0; i < 9; ++i) {
        s.push_back(std::string(30, 'b'));
    }
    REQUIRE(s.capacity() == 16);
    s.shrink_to_fit();
    REQUIRE(s.capacity() == 9);
    REQUIRE(s[8] == std::string(30, 'b'));
}

TEST_CASE("realloc_vector_copy_move_swap_assign") {
    auto a = ud::realloc_vector<std::string>();
    for (int i = 0; i < 10; ++i) {
        a.push_back(std::to_string(i));
    }

    auto b = a;
    REQUIRE(b.size() == 10);
    REQUIRE(b[9] == "9");
    REQUIRE(b.data() != a.data());

    auto c = ud::realloc_vector<std::string>(a, a.get_allocator());
    REQUIRE(c.size() == 10);

    auto const* data = a.data();
    auto d = std::move(a);
    REQUIRE(d.data() == data);
    REQUIRE(a.empty()); // NOLINT(bugprone-use-after-move,hicpp-invalid-access-moved)
    REQUIRE(a.capacity() == 0);

    auto e = ud::realloc_vector<std::string>(std::move(d), d.get_allocator()); // NOLINT(bugprone-use-after-move)
    REQUIRE(e.data() == data);

    auto f = ud::realloc_vector<std::string>();
    f.push_back("x");
    f = b;
    REQUIRE(f.size() == 10);
    auto const& same = f;
    f = same;
    REQUIRE(f.size() == 10);
    f = std::move(e);
    REQUIRE(f.data() == data);

    swap(f, c);
    REQUIRE(c.data() == data);
    REQUIRE(f.size() == 10);

    auto const words = std::vector<std::string>{"one", "two", "three"};
    f.assign(words.begin(), words.end());
    REQUIRE(f.size() == 3);
    REQUIRE(f[2] == "three");

    auto in = rv_numbers_stream();
    auto g = ud::realloc_vector<int>(std::istream_iterator<int>(in), std::istream_iterator<int>());
    REQUIRE(g.size() == 10);
    REQUIRE(g[9] == 10);
}

#if ANKERL_UNORDERED_DENSE_HAS_EXCEPTIONS()

TEST_CASE("realloc_vector_a_throwing_copy_during_growth_changes_nothing") {
    REQUIRE(rv_throwing_copy::live == 0);
    {
        auto v = ud::realloc_vector<rv_throwing_copy>();
        for (int i = 0; i < 8; ++i) {
            v.emplace_back(i);
        }
        REQUIRE(v.size() == v.capacity());
        for (int fail_at = 0; fail_at < 8; ++fail_at) { // the eight copies of the old elements
            auto const* data = v.data();
            rv_throwing_copy::copies_until_throw = fail_at;
            REQUIRE_THROWS_AS(v.emplace_back(100), std::runtime_error);
            REQUIRE(v.size() == 8);
            REQUIRE(v.capacity() == 8);
            REQUIRE(v.data() == data);
            for (int i = 0; i < 8; ++i) {
                REQUIRE(v[static_cast<std::size_t>(i)].value == i);
            }
            REQUIRE(rv_throwing_copy::live == 8);
        }
        rv_throwing_copy::copies_until_throw = -1;
        v.emplace_back(8);
        REQUIRE(v.size() == 9);
        REQUIRE(rv_throwing_copy::live == 9);

        // reserve takes the same path without a new element
        rv_throwing_copy::copies_until_throw = 3;
        REQUIRE_THROWS_AS(v.reserve(100), std::runtime_error);
        REQUIRE(v.size() == 9);
        REQUIRE(v.capacity() == 16);
        REQUIRE(rv_throwing_copy::live == 9);
        rv_throwing_copy::copies_until_throw = -1;
    }
    REQUIRE(rv_throwing_copy::live == 0);
}

TEST_CASE("realloc_vector_a_throwing_constructor_during_growth_changes_nothing") {
    auto v = ud::realloc_vector<rv_checked>();
    v.emplace_back(1);
    v.emplace_back(2);
    REQUIRE(v.size() == v.capacity());
    auto const* data = v.data();
    REQUIRE_THROWS_AS(v.emplace_back(-1), std::invalid_argument);
    REQUIRE(v.size() == 2);
    REQUIRE(v.capacity() == 2);
    REQUIRE(v.data() == data);
    REQUIRE(v[1].value == 2);

    auto s = ud::realloc_vector<rv_throwing_copy>();
    s.emplace_back(1);
    rv_throwing_copy::copies_until_throw = 0;
    auto const extra = rv_throwing_copy(5);
    REQUIRE_THROWS_AS(s.push_back(extra), std::runtime_error); // the new element itself throws
    rv_throwing_copy::copies_until_throw = -1;
    REQUIRE(s.size() == 1);
    REQUIRE(s[0].value == 1);
}

TEST_CASE("realloc_vector_too_large") {
    auto v = ud::realloc_vector<rv_pair_u64>();
    REQUIRE_THROWS_AS(v.reserve(ud::realloc_vector<rv_pair_u64>::max_size() + 1), std::length_error);
    REQUIRE(v.capacity() == 0);
}

#endif

TEST_CASE("realloc_map_relocates_a_declared_mapped_type") {
    REQUIRE(rv_owner::live == 0);
    {
        auto map = ud::realloc_map<std::uint64_t, rv_owner>();
        for (int i = 0; i < 5000; ++i) {
            map.try_emplace(static_cast<std::uint64_t>(i), i);
        }
        REQUIRE(rv_owner::live == 5000);
        for (int i = 0; i < 5000; i += 3) {
            REQUIRE(map.erase(static_cast<std::uint64_t>(i)) == 1);
        }
        REQUIRE(rv_owner::live == static_cast<int>(map.size()));
        for (auto const& [k, v] : map) {
            REQUIRE(*v.p == static_cast<int>(k));
        }
    }
    REQUIRE(rv_owner::live == 0);
}

TEST_CASE("realloc_vector_of_an_incomplete_type") {
    auto root = rv_node();
    for (int i = 0; i < 100; ++i) {
        root.children.emplace_back();
        root.children.back().value = i;
        root.children.back().children.emplace_back();
    }
    REQUIRE(root.children.size() == 100);
    REQUIRE(root.children[99].value == 99);
    REQUIRE(root.children[99].children.size() == 1);
}

TEST_CASE("realloc_map_round_trips") {
    constexpr auto n = std::uint64_t{300000};
    auto map = rv_map_t();
    for (std::uint64_t i = 0; i < n; ++i) {
        map[i] = i * 2;
    }
    REQUIRE(map.size() == n);
    for (std::uint64_t i = 0; i < n; i += 7) {
        auto it = map.find(i);
        REQUIRE(it != map.end());
        REQUIRE(it->second == i * 2);
    }
    for (std::uint64_t i = 0; i < n; i += 2) {
        REQUIRE(map.erase(i) == 1);
    }
    REQUIRE(map.size() == n / 2);

    auto copy = map;
    REQUIRE(copy == map);

    auto values = std::move(map).extract();
    REQUIRE(values.size() == n / 2);
    auto again = rv_map_t();
    again.replace(std::move(values));
    REQUIRE(again == copy);

    auto set = rv_set_t();
    for (std::uint64_t i = 0; i < n; ++i) {
        set.insert(i);
    }
    REQUIRE(set.size() == n);
    REQUIRE(set.contains(n - 1));
    REQUIRE(!set.contains(n));
}
