#include <ankerl/unordered_dense.h>

#include <app/bombing_allocator.h>
#include <app/doctest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <functional>
#include <memory>
#include <new>
#include <type_traits>
#include <utility>
#include <vector>

// Issue #182. reserve, rehash, replace and growing on insert all need a bigger bucket array, and
// all of them used to give the old one back before asking for the new one. When the ask failed the
// table was left holding values with no buckets to find them by, which no operation is prepared
// for: do_find returns early only while m_values is empty, so a non-empty table with no buckets
// probed a container of length zero and crashed.
//
// Each of them now allocates the new array beside the old one, so a failure leaves the table exactly
// as it was.
namespace {

using pair_t = std::pair<int, int>;

// Carries a map type into a generic lambda.
template <typename T>
struct type_tag {
    using type = T;
};

template <typename Map>
auto filled(int count) -> Map {
    auto map = Map();
    for (int i = 0; i < count; ++i) {
        map[i] = i;
    }
    return map;
}

// The table has to agree with itself: everything size() counts has to be reachable, and everything
// reachable has to have the value it was given.
template <typename Map>
void require_consistent(Map const& map, int searched_up_to) {
    auto found = 0;
    for (int i = 0; i < searched_up_to; ++i) {
        auto it = map.find(i);
        if (it != map.end()) {
            REQUIRE(it->second == i);
            ++found;
        }
    }
    REQUIRE(map.size() == static_cast<std::size_t>(found));

    // Iteration has to see exactly the same elements.
    auto iterated = std::size_t{0};
    for (auto const& entry : map) {
        REQUIRE(map.find(entry.first) != map.end());
        ++iterated;
    }
    REQUIRE(iterated == map.size());
}

// Runs op with a growing allocation budget and holds the table to the same standard after each
// failure. Which allocation inside op is the bucket one is not worth guessing -- it moves as the
// code changes, and how many allocations precede it differs by standard library, since MSVC's
// debug iterators take one through the allocator for every container that gets constructed. So
// rather than a fixed number of budgets, this walks upwards until the budget is large enough for
// op to run to completion, which is the point at which every allocation it makes has had its turn
// at failing. The bound is only a runaway guard.
#if ANKERL_TEST_CAN_BOMB_ALLOCATIONS()
template <typename Map, typename Op>
void require_survives_every_allocation_failure(int start_size, int searched_up_to, Op op) {
    auto failures = 0;
    auto completed = false;
    for (int budget = 0; budget < 1000 && !completed; ++budget) {
        auto map = filled<Map>(start_size);
        auto const before_size = map.size();

        try {
            auto const bomb = test::bomb_after(budget);
            op(map);
            // still armed: a failure that op swallowed, as shrink_to_fit() may, is not the end
            completed = test::g_allocations_until_throw >= 0;
        } catch (std::bad_alloc const&) {
            ++failures;
        }

        require_consistent(map, searched_up_to);
        // Nothing is ever lost: the table either did the whole thing or none of it.
        REQUIRE(map.size() >= before_size);
    }
    // Both halves matter: without a failure the test is vacuous, and without a completion it never
    // reached the end of op and the later allocations went untested.
    REQUIRE(failures > 0);
    REQUIRE(completed);
}
#endif

template <typename Alloc>
using map_of = ankerl::unordered_dense::map<int, int, ankerl::unordered_dense::hash<int>, std::equal_to<int>, Alloc>;

template <typename Alloc>
using segmented_map_of =
    ankerl::unordered_dense::segmented_map<int, int, ankerl::unordered_dense::hash<int>, std::equal_to<int>, Alloc>;

// Counts down like bombing_allocator, and instances with another id do not compare equal.
template <typename T>
struct bombing_id_allocator : test::bombing_allocator<T> {
    using value_type = T;
    using is_always_equal = std::false_type;

    int m_id = 0;

    explicit bombing_id_allocator(int id)
        : m_id(id) {}
    template <typename U>
    // NOLINTNEXTLINE(google-explicit-constructor,hicpp-explicit-conversions)
    bombing_id_allocator(bombing_id_allocator<U> const& other) noexcept
        : m_id(other.m_id) {}

    friend auto operator==(bombing_id_allocator const& a, bombing_id_allocator const& b) noexcept -> bool {
        return a.m_id == b.m_id;
    }
    friend auto operator!=(bombing_id_allocator const& a, bombing_id_allocator const& b) noexcept -> bool {
        return !(a == b);
    }
};

// A value container that cannot shrink: realloc_vector and boost's vector let that failure out. A flag
// and not always, because MSVC warns about what comes after a call that never returns.
struct no_shrink_vector : std::vector<pair_t> {
    using std::vector<pair_t>::vector;
    static inline bool s_can_shrink = false; // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)

    void shrink_to_fit() {
        if (!s_can_shrink) {
            throw std::bad_alloc{};
        }
    }
};

using bombing_map = map_of<test::bombing_allocator<pair_t>>;
using bombing_segmented_map = segmented_map_of<test::bombing_allocator<pair_t>>;

} // namespace

// Every case below makes an allocation fail on purpose; see ANKERL_TEST_CAN_BOMB_ALLOCATIONS. The
// legs that cannot run them are the MSVC ones, and MinGW covers Windows here.
#if ANKERL_TEST_CAN_BOMB_ALLOCATIONS()

TEST_CASE("reserve_that_cannot_allocate_leaves_the_table_alone") {
    require_survives_every_allocation_failure<bombing_map>(100, 200, [](bombing_map& map) {
        map.reserve(100000);
    });
}

TEST_CASE("rehash_that_cannot_allocate_leaves_the_table_alone") {
    require_survives_every_allocation_failure<bombing_map>(100, 200, [](bombing_map& map) {
        map.rehash(100000);
    });
}

TEST_CASE("replace_that_cannot_allocate_leaves_the_table_alone") {
    require_survives_every_allocation_failure<bombing_map>(100, 6000, [](bombing_map& map) {
        // Built with the countdown already running, so whichever allocation fails first is the one
        // under test -- including the ones inside replace() itself.
        auto container = bombing_map::value_container_type{};
        for (int i = 0; i < 5000; ++i) {
            container.emplace_back(i, i);
        }
        map.replace(std::move(container));
    });
}

// Another allocator that does not propagate: the values move one at a time into memory that
// replace() has to allocate, after it has emptied the index.
TEST_CASE("replace_from_another_allocator_that_cannot_allocate_leaves_a_usable_table") {
    using alloc = bombing_id_allocator<pair_t>;
    using map_under_test = map_of<alloc>;
    auto failures = 0;
    auto completed = false;
    for (int budget = 0; budget < 100 && !completed; ++budget) {
        auto map = map_under_test(alloc(1));
        for (int i = 0; i < 10; ++i) {
            map[i] = i;
        }
        auto container = map_under_test::value_container_type(alloc(2));
        for (int i = 0; i < 100; ++i) {
            container.emplace_back(i, i);
        }
        try {
            auto const bomb = test::bomb_after(budget);
            map.replace(std::move(container));
            completed = true;
            REQUIRE(map.size() == 100);
        } catch (std::bad_alloc const&) {
            ++failures;
        }
        require_consistent(map, 200);
        map[150] = 150;
        require_consistent(map, 200);
    }
    REQUIRE(failures > 0);
    REQUIRE(completed);
}

// merge() took an element out of the source before it knew that there was room for it.
TEST_CASE("merge_that_cannot_allocate_loses_nothing") {
    auto check = [](auto tag, int num, std::size_t reserved) {
        using map_under_test = typename decltype(tag)::type;
        auto failures = 0;
        auto completed = false;
        for (int budget = 0; budget < 1000 && !completed; ++budget) {
            auto target = filled<map_under_test>(16);
            auto source = map_under_test();
            source.reserve(reserved);
            for (int i = 8; i < num; ++i) { // the first eight are in both
                source[i] = i;
            }
            try {
                auto const bomb = test::bomb_after(budget);
                target.merge(source);
                completed = true;
            } catch (std::bad_alloc const&) {
                ++failures;
            }
            REQUIRE(target.size() + source.size() == static_cast<std::size_t>(num) + 8U);
            require_consistent(target, num);
            require_consistent(source, num);
            for (int i = 0; i < num; ++i) {
                REQUIRE((target.contains(i) || source.contains(i)));
            }
        }
        REQUIRE(failures > 0);
        REQUIRE(completed);
    };
    SUBCASE("map") {
        check(type_tag<bombing_map>{}, 3000, 0);
    }
    // The index of the source is emptied at the first key taken, whose own allocation may then fail (#431).
    SUBCASE("map, sparse source") {
        check(type_tag<bombing_map>{}, 48, 10000);
    }
    SUBCASE("segmented map") {
        check(type_tag<bombing_segmented_map>{}, 3000, 0);
    }
    SUBCASE("deque map") {
        check(type_tag<map_of<std::deque<pair_t, test::bombing_allocator<pair_t>>>>{}, 3000, 0);
    }
}

// The one reachable without asking for anything: an ordinary insert loop, growing.
TEST_CASE("growing_on_insert_that_cannot_allocate_leaves_the_table_alone") {
    require_survives_every_allocation_failure<bombing_map>(100, 4000, [](bombing_map& map) {
        for (int i = 100; i < 3000; ++i) {
            map[i] = i;
        }
    });
}

TEST_CASE("the_segmented_map_survives_the_same_failures") {
    require_survives_every_allocation_failure<bombing_segmented_map>(100, 4000, [](bombing_segmented_map& map) {
        for (int i = 100; i < 3000; ++i) {
            map[i] = i;
        }
    });

    require_survives_every_allocation_failure<bombing_segmented_map>(100, 200, [](bombing_segmented_map& map) {
        map.reserve(100000);
    });
}

#endif

namespace {

// What index_order_allocator saw when an index array was given back after a newer one was made.
struct index_order {
    unsigned char const* newest = nullptr;
    std::size_t newest_size = 0;
    int released_before_write = 0;
    int released_after_write = 0;
};

// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables)
index_order g_index_order;

// Fills an index array with a pattern when it hands it out, and looks whether the newest one still
// has it when an older one comes back. A stand-in for the resident set: pages that were not written
// are not resident.
template <typename T>
struct index_order_allocator {
    using value_type = T;
    static constexpr auto pattern = static_cast<unsigned char>(0xa5);
    static constexpr bool is_index =
        std::is_same_v<T, ankerl::unordered_dense::detail::group_block<ankerl::unordered_dense::bucket_type::group>>;

    index_order_allocator() = default;
    template <typename U>
    // NOLINTNEXTLINE(google-explicit-constructor,hicpp-explicit-conversions)
    index_order_allocator(index_order_allocator<U> const& /*unused*/) noexcept {}

    auto allocate(std::size_t n) -> T* {
        auto* p = std::allocator<T>{}.allocate(n);
        if constexpr (is_index) {
            std::memset(static_cast<void*>(p), pattern, n * sizeof(T));
            // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
            g_index_order.newest = reinterpret_cast<unsigned char const*>(p);
            g_index_order.newest_size = n * sizeof(T);
        }
        return p;
    }

    void deallocate(T* p, std::size_t n) {
        if constexpr (is_index) {
            auto& order = g_index_order;
            if (static_cast<void const*>(p) == order.newest) {
                order.newest = nullptr;
            } else if (order.newest != nullptr) {
                auto const untouched = std::all_of(order.newest, order.newest + order.newest_size, [](unsigned char c) {
                    return c == pattern;
                });
                ++(untouched ? order.released_before_write : order.released_after_write);
            }
        }
        std::allocator<T>{}.deallocate(p, n);
    }

    friend auto operator==(index_order_allocator /*unused*/, index_order_allocator /*unused*/) noexcept -> bool {
        return true;
    }
    friend auto operator!=(index_order_allocator /*unused*/, index_order_allocator /*unused*/) noexcept -> bool {
        return false;
    }
};

struct hash_that_may_throw {
    auto operator()(int x) const noexcept(false) -> std::uint64_t {
        return ankerl::unordered_dense::hash<int>{}(x);
    }
};

// Each way to a new index array, on a table that has one.
template <typename Map>
void replace_index_arrays() {
    g_index_order = {};
    auto map = filled<Map>(3000); // grows on insert
    map.reserve(20000);
    map.rehash(0); // shrinks
    require_consistent(map, 4000);
    auto values = std::move(map).extract();
    for (int i = 3000; i < 4000; ++i) {
        values.emplace_back(i, i);
    }
    map.replace(std::move(values));
    require_consistent(map, 5000);
}

} // namespace

// A hash that may throw needs the old index until the new one is complete.
TEST_CASE("the_old_index_goes_before_the_new_one_is_written") {
    using alloc_t = index_order_allocator<pair_t>;
    using maybe_throwing_map = ankerl::unordered_dense::map<int, int, hash_that_may_throw, std::equal_to<int>, alloc_t>;

    replace_index_arrays<map_of<alloc_t>>();
    REQUIRE(g_index_order.released_before_write > 5);
    REQUIRE(g_index_order.released_after_write == 0);

    replace_index_arrays<segmented_map_of<alloc_t>>();
    REQUIRE(g_index_order.released_before_write > 5);
    REQUIRE(g_index_order.released_after_write == 0);

    replace_index_arrays<maybe_throwing_map>();
    REQUIRE(g_index_order.released_after_write > 5);
}

// rehash() emptied the index and then shrank the values.
TEST_CASE("rehash_with_values_that_cannot_shrink_leaves_the_table_alone") {
    auto map = filled<map_of<no_shrink_vector>>(100);
    REQUIRE_THROWS_AS(map.rehash(0), std::bad_alloc);
    REQUIRE(map.size() == 100);
    require_consistent(map, 200);
    REQUIRE_THROWS_AS(map.rehash(100000), std::bad_alloc);
    REQUIRE(map.size() == 100);
    require_consistent(map, 200);

    no_shrink_vector::s_can_shrink = true;
    map.rehash(100000);
    no_shrink_vector::s_can_shrink = false;
    REQUIRE(map.bucket_count() >= 100000);
    require_consistent(map, 200);
}

// Shrinking is the other direction, and it is not in the harness above because it cannot fail:
// it hands storage back rather than asking for it, so there is no allocation to bomb. It needs its
// own case anyway, because the container that grows in place -- the segmented and custom ones --
// has to be told to shrink now that the caller no longer empties it first. Getting that wrong
// leaves the array at its old size, which is what rehash's own test caught.
TEST_CASE_MAP("shrinking_the_bucket_array_keeps_it_consistent", int, int) {
    auto map = filled<map_t>(2000);

    map.rehash(100000);
    auto const grown = map.bucket_count();
    REQUIRE(grown >= 100000);

    map.rehash(0);
    REQUIRE(map.bucket_count() < grown);
    REQUIRE(map.bucket_count() >= map.size());
    require_consistent(map, 3000);
}
