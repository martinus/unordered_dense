#include <ankerl/small_map.h>
#include <ankerl/unordered_dense.h>

#include <app/counter.h>
#include <app/counting_allocator.h>
#include <app/doctest.h>

#include <algorithm>  // for copy
#include <cstddef>    // for size_t, ptrdiff_t
#include <cstdint>    // for uint64_t
#include <functional> // for equal_to, function
#include <iterator>   // for inserter, make_move_iterator
#include <limits>     // for numeric_limits
#include <memory>     // for unique_ptr
#include <new>
#include <stdexcept> // for out_of_range, runtime_error
#include <string>
#include <string_view>
#include <type_traits>
#include <utility> // for as_const, exchange, move, pair
#include <vector>

// small_map and small_set hold the same elements in the same order as map and set whatever state
// they are in, so most of this compares the two after every operation. The sizes to watch are N, the
// block's capacities 8, 16 and 32, and 33, where the ordinary map takes over.
namespace {

namespace ud = ankerl::unordered_dense;

struct sm_rng {
    std::uint64_t state = 0x9e3779b97f4a7c15U;

    auto operator()(std::size_t below) -> std::size_t {
        state ^= state << 13U;
        state ^= state >> 7U;
        state ^= state << 17U;
        return static_cast<std::size_t>(state % below);
    }
};

template <class Small, class Ref>
void require_same(Small const& small, Ref const& ref) {
    REQUIRE(small.size() == ref.size());
    REQUIRE(small.empty() == ref.empty());
    REQUIRE(static_cast<std::size_t>(small.end() - small.begin()) == ref.size());
    auto it = small.begin();
    for (auto const& expected : ref) {
        REQUIRE(*it == expected);
        ++it;
    }
    if (small.is_small()) {
        REQUIRE(small.size() <= Small::inline_capacity);
    }
}

// make(i) is the i-th key, universe how many of them there are.
template <class Small, class Ref, class Make>
void compare_random_operations(std::size_t universe, Make make) {
    auto rng = sm_rng{};
    Small small[2]; // NOLINT(modernize-avoid-c-arrays)
    Ref ref[2];     // NOLINT(modernize-avoid-c-arrays)
    for (int step = 0; step < 6000; ++step) {
        auto const which = rng(2);
        auto& a = small[which];
        auto& b = small[1 - which];
        auto& ra = ref[which];
        auto& rb = ref[1 - which];
        auto const key = make(rng(universe));
        auto const value = static_cast<int>(rng(1000));
        switch (rng(18)) {
        case 0:
        case 1:
        case 2: {
            auto const r = a.try_emplace(key, value);
            auto const expected = ra.try_emplace(key, value);
            REQUIRE(r.second == expected.second);
            REQUIRE(r.first - a.begin() == expected.first - ra.begin());
            break;
        }
        case 3:
            REQUIRE(a.insert({key, value}).second == ra.insert({key, value}).second);
            break;
        case 4:
            REQUIRE(a.emplace(key, value).second == ra.emplace(key, value).second);
            break;
        case 5:
            REQUIRE(a.insert_or_assign(key, value).second == ra.insert_or_assign(key, value).second);
            break;
        case 6:
            a[key] = value;
            ra[key] = value;
            break;
        case 7:
        case 8:
        case 9:
            REQUIRE(a.erase(key) == ra.erase(key));
            break;
        case 10:
            if (!ra.empty()) {
                auto const at = static_cast<std::ptrdiff_t>(rng(ra.size()));
                auto const it = a.erase(a.begin() + at);
                auto const expected = ra.erase(ra.begin() + at);
                REQUIRE(it - a.begin() == expected - ra.begin());
            }
            break;
        case 11: {
            auto const first = static_cast<std::ptrdiff_t>(rng(ra.size() + 1));
            auto const last = first + static_cast<std::ptrdiff_t>(rng(ra.size() + 1 - static_cast<std::size_t>(first)));
            a.erase(a.cbegin() + first, a.cbegin() + last);
            ra.erase(ra.cbegin() + first, ra.cbegin() + last);
            break;
        }
        case 12:
            b = a;
            rb = ra;
            REQUIRE(a == b);
            break;
        case 13:
            b = std::move(a);
            REQUIRE(a.empty()); // NOLINT(bugprone-use-after-move,hicpp-invalid-access-moved) left empty and usable
            rb = std::move(ra);
            ra.clear(); // NOLINT(bugprone-use-after-move,hicpp-invalid-access-moved)
            break;
        case 14:
            swap(a, b);
            swap(ra, rb);
            break;
        case 15:
            if (rng(4) == 0) {
                a.clear();
                ra.clear();
            } else {
                a.reserve(rng(40));
            }
            break;
        case 16: {
            auto const limit = static_cast<int>(rng(1000));
            auto pred = [&](auto const& e) {
                return e.second == limit || e.first == key;
            };
            REQUIRE(std::erase_if(a, pred) == std::erase_if(ra, pred));
            break;
        }
        default: {
            // back to inline, and through the copy constructor
            auto copy = a;
            a = Small();
            REQUIRE(a.is_small());
            a.insert(copy.begin(), copy.end());
            break;
        }
        }
        require_same(a, ra);
        require_same(b, rb);
        auto const other = make(rng(universe));
        auto const& ca = a;
        REQUIRE((ca.find(other) == ca.end()) == (ra.find(other) == ra.end()));
        REQUIRE(ca.contains(other) == ra.contains(other));
        REQUIRE(ca.count(other) == ra.count(other));
        if (ra.contains(other)) {
            REQUIRE(ca.at(other) == ra.at(other));
        }
    }
}

template <std::size_t N>
void compare_integer_and_string_keys() {
    for (auto universe : {std::size_t{6}, std::size_t{20}, std::size_t{70}}) {
        compare_random_operations<ud::small_map<std::uint64_t, int, N>, ud::map<std::uint64_t, int>>(universe, [](auto i) {
            return std::uint64_t{i};
        });
        compare_random_operations<ud::small_map<std::string, int, N>, ud::map<std::string, int>>(universe, [](auto i) {
            return std::to_string(i) + std::string(i % 3 * 20, 'x');
        });
    }
}

struct same_for_all {
    auto operator()(int /*key*/) const noexcept -> std::size_t {
        return 0;
    }
};

struct sm_string_hash {
    using is_transparent = void;
    using is_avalanching = void;

    auto operator()(std::string_view s) const noexcept -> std::uint64_t {
        return ud::hash<std::string_view>{}(s);
    }
};

// Throws at the calls-th call from now; never if that is negative.
struct throwing_hash {
    int* calls;

    auto operator()(std::string const& key) const -> std::uint64_t {
        if (*calls >= 0 && (*calls)-- == 0) {
            throw std::runtime_error("hash");
        }
        return ud::hash<std::string>{}(key);
    }
};

// A function object with a resource, whose copies throw on demand. Destroyed twice, it frees twice.
struct throwing_copy {
    int* copies;
    std::vector<int> resource = std::vector<int>(3, 1);

    explicit throwing_copy(int* c)
        : copies(c) {}
    throwing_copy(throwing_copy const& other)
        : copies(other.copies)
        , resource(other.resource) {
        if (*copies >= 0 && (*copies)-- == 0) {
            throw std::runtime_error("copy");
        }
    }
    throwing_copy(throwing_copy&&) = default;
    auto operator=(throwing_copy const&) -> throwing_copy& = default;
    auto operator=(throwing_copy&&) -> throwing_copy& = default;
    ~throwing_copy() = default;

    auto operator()(int key) const -> std::size_t {
        return static_cast<std::size_t>(key + resource.at(0));
    }
};

struct allocator_log {
    int foreign = 0;      // memory freed through an allocator it does not belong to
    int until_throw = -1; // the allocation that many from now fails; never if negative
    int live = 0;         // constructed and not destroyed
};

// Not assignable and compares by identity, like std::pmr::polymorphic_allocator, which not every
// library this runs on has. With Swaps = std::true_type it propagates on swap.
template <class T, class Swaps = std::false_type>
struct fixed_allocator {
    using value_type = T;
    using propagate_on_container_swap = Swaps;
    int id;
    allocator_log* log;

    fixed_allocator(int i, allocator_log* l)
        : id(i)
        , log(l) {}
    template <class U>
    // NOLINTNEXTLINE(google-explicit-constructor,hicpp-explicit-conversions)
    fixed_allocator(fixed_allocator<U, Swaps> const& other)
        : id(other.id)
        , log(other.log) {}
    fixed_allocator(fixed_allocator const&) = default;
    auto operator=(fixed_allocator const&) -> fixed_allocator& = delete;
    ~fixed_allocator() = default;

    static constexpr std::size_t extra = alignof(T) > sizeof(int) ? alignof(T) : sizeof(int);

    auto allocate(std::size_t n) -> T* {
        if (log->until_throw >= 0 && log->until_throw-- == 0) {
            throw std::bad_alloc();
        }
        auto* memory = static_cast<unsigned char*>(::operator new(n * sizeof(T) + extra));
        ::new (static_cast<void*>(memory)) int(id);
        return reinterpret_cast<T*>(memory + extra); // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
    }
    void deallocate(T* p, std::size_t /*n*/) noexcept {
        auto* memory = reinterpret_cast<unsigned char*>(p) - extra; // NOLINT
        if (*reinterpret_cast<int*>(memory) != id) {                // NOLINT
            ++log->foreign;
        }
        ::operator delete(memory);
    }
    template <class U, class... Args>
    void construct(U* p, Args&&... args) {
        ::new (static_cast<void*>(p)) U(std::forward<Args>(args)...);
        ++log->live;
    }
    template <class U>
    void destroy(U* p) {
        p->~U();
        --log->live;
    }
    friend void swap(fixed_allocator& a, fixed_allocator& b) noexcept {
        std::swap(a.id, b.id);
        std::swap(a.log, b.log);
    }
    template <class U>
    auto operator==(fixed_allocator<U, Swaps> const& other) const -> bool {
        return id == other.id;
    }
    template <class U>
    auto operator!=(fixed_allocator<U, Swaps> const& other) const -> bool {
        return id != other.id;
    }
};

// Finds nothing any more once it has been moved from.
struct seeded_hash {
    std::string seed = "seed";

    auto operator()(int key) const -> std::size_t {
        return std::hash<std::string>{}(seed + std::to_string(key));
    }
};

// Its move throws at the moves-th call from now; never if that is negative.
struct throwing_move {
    int value;
    int* moves;

    throwing_move(int v, int* m)
        : value(v)
        , moves(m) {}
    throwing_move(throwing_move&& other) // NOLINT(hicpp-noexcept-move,performance-noexcept-move-constructor)
        : value(std::exchange(other.value, -1))
        , moves(other.moves) {
        if (*moves >= 0 && (*moves)-- == 0) {
            throw std::runtime_error("move");
        }
    }
    throwing_move(throwing_move const&) = delete;
    auto operator=(throwing_move const&) -> throwing_move& = delete;
    auto operator=(throwing_move&&) -> throwing_move& = delete;
    ~throwing_move() = default;

    friend auto operator==(throwing_move const& a, throwing_move const& b) -> bool {
        return a.value == b.value;
    }
};

struct throwing_move_hash {
    auto operator()(throwing_move const& x) const -> std::size_t {
        return static_cast<std::size_t>(x.value);
    }
};

void function_a() {}
void function_b() {}

struct never_called {
    auto operator()(int /*key*/) const -> std::size_t {
        throw std::runtime_error("the hash is not to be called");
    }
};

} // namespace

TEST_CASE("small_map_like_map") {
    compare_integer_and_string_keys<1>();
    compare_integer_and_string_keys<4>();
    compare_integer_and_string_keys<11>();
    compare_integer_and_string_keys<40>(); // more inline elements than a block holds: there is none
}

TEST_CASE("small_map_all_hashes_equal") {
    compare_random_operations<ud::small_map<int, int, 3, same_for_all>, ud::map<int, int, same_for_all>>(60, [](auto i) {
        return static_cast<int>(i);
    });
}

TEST_CASE("small_map_counts_objects") {
    // counter::obj points at itself, and checks that every operation is on a living object
    auto counts = counter();
    INFO(counts);
    {
        using small_t = ud::small_map<counter::obj, counter::obj, 4, std::hash<counter::obj>>;
        auto map = small_t();
        for (std::size_t i = 0; i < 40; ++i) {
            map.try_emplace({i, counts}, i, counts);
            auto copy = map;
            auto moved = std::move(copy);
            REQUIRE(moved == map);
            moved.erase(moved.begin());
            REQUIRE(moved.size() == i);
            copy = moved; // NOLINT(bugprone-use-after-move,hicpp-invalid-access-moved)
            REQUIRE(copy == moved);
        }
    }
    counts.check_all_done();
}

TEST_CASE("small_map_allocations") {
    using value_t = std::pair<std::uint64_t, std::uint64_t>;
    using alloc_t = counting_allocator<value_t>;
    using small_t = ud::
        small_map<std::uint64_t, std::uint64_t, 4, ud::hash<std::uint64_t>, std::equal_to<std::uint64_t>, alloc_t>; // NOLINT
    auto counts = counts_for_allocator();
    {
        auto map = small_t(alloc_t(&counts));
        // allocations and deallocations so far, by the number of elements
        auto expect = [&](std::size_t upto, std::size_t measurements) {
            for (auto i = map.size(); i < upto; ++i) {
                map.try_emplace(i, i);
            }
            REQUIRE(map.size() == upto);
            REQUIRE(counts.size() == measurements);
        };
        expect(4, 0);
        REQUIRE(map.is_small());
        expect(8, 1);
        REQUIRE(!map.is_small());
        expect(16, 3);
        expect(32, 5);
        map.clear();
        REQUIRE(counts.size() == 5); // kept
        expect(32, 5);
        auto moved = std::move(map);
        REQUIRE(counts.size() == 5); // a block moves as a pointer
        REQUIRE(moved.size() == 32);
    }
    REQUIRE(counts.outstanding_bytes() == 0);
}

TEST_CASE("small_map_hash_not_called_while_inline") {
    auto map = ud::small_map<int, int, 4, never_called>();
    for (int i = 0; i < 4; ++i) {
        map[i] = i;
    }
    REQUIRE(map.at(3) == 3);
    REQUIRE(map.erase(0) == 1);
    REQUIRE(!map.contains(0));
    map[4] = 4;
    REQUIRE_THROWS_AS(map.try_emplace(5, 5), std::runtime_error);
    REQUIRE(map.size() == 4); // unchanged by the insert that failed
    REQUIRE(map.at(4) == 4);
}

TEST_CASE("small_map_argument_is_an_element") {
    auto const text = [](int i) {
        return std::string(30, 'v') + std::to_string(i);
    };
    for (int fill = 1; fill < 40; ++fill) {
        auto map = ud::small_map<int, std::string>();
        for (int i = 0; i < fill; ++i) {
            map.try_emplace(i, text(i));
        }
        map.try_emplace(1000, map.begin()->second);
        REQUIRE(map.at(1000) == text(0));
        REQUIRE(map.at(0) == text(0));
    }
}

TEST_CASE("small_map_transparent") {
    auto map = ud::small_map<std::string, int, 2, sm_string_hash, std::equal_to<>>();
    for (int i = 0; i < 40; ++i) {
        auto const name = std::to_string(i);
        auto const key = std::string_view(name);
        REQUIRE(map.try_emplace(key, i).second);
        REQUIRE(map.find(key)->second == i);
        REQUIRE(map.at(key) == i);
        REQUIRE(std::as_const(map).at(key) == i);
        REQUIRE(map[key] == i);
        REQUIRE(!map.insert_or_assign(key, i).second);
        REQUIRE(map.equal_range(key).second - map.equal_range(key).first == 1);
        REQUIRE(map.count(key) == 1);
        REQUIRE(!map.contains(std::string_view("no")));
    }
    REQUIRE(map.erase(std::string_view("7")) == 1);
    REQUIRE_THROWS_AS(static_cast<void>(map.at(std::string_view("7"))), std::out_of_range);
}

TEST_CASE("small_map_move_only") {
    auto map = ud::small_map<int, std::unique_ptr<int>, 2>();
    for (int i = 0; i < 40; ++i) {
        map.try_emplace(i, std::make_unique<int>(i));
        auto moved = std::move(map);
        map = std::move(moved);
        REQUIRE(*map.at(i) == i);
    }
}

TEST_CASE("small_set") {
    auto set = ud::small_set<std::string, 3>();
    auto ref = ud::set<std::string>();
    for (int i = 0; i < 40; ++i) {
        REQUIRE(set.insert(std::to_string(i % 37)).second == ref.insert(std::to_string(i % 37)).second);
        require_same(set, ref);
    }
    for (int i = 0; i < 40; i += 3) {
        REQUIRE(set.erase(std::to_string(i)) == ref.erase(std::to_string(i)));
        require_same(set, ref);
    }
}

TEST_CASE("small_map_noexcept_and_size") {
    using ints = ud::small_map<std::uint64_t, std::uint64_t>;
    static_assert(std::is_nothrow_move_constructible_v<ints>);
    static_assert(std::is_nothrow_move_assignable_v<ints>);
    static_assert(std::is_nothrow_swappable_v<ints>);
    static_assert(std::is_nothrow_default_constructible_v<ints>);
    // the elements take the space the map needs anyway
    static_assert(sizeof(ints) <= sizeof(ud::map<std::uint64_t, std::uint64_t>) + 8 || sizeof(void*) != 8);
    auto map = ints{{1, 2}, {3, 4}, {1, 5}};
    REQUIRE(map.size() == 2);
    REQUIRE(map.at(1) == 2);
    map.data()->second = 9;
    REQUIRE(map.at(1) == 9);
    static_assert(std::is_same_v<ints::mapped_type, std::uint64_t>);
    static_assert(std::is_same_v<decltype(std::declval<ud::small_set<int>&>().data()), int const*>);
}

TEST_CASE("small_map_arguments_kept_if_key_is_present") {
    // as map does: what is not inserted is not moved from
    for (int fill : {1, 10, 40}) {
        auto map = ud::small_map<int, std::unique_ptr<int>>();
        for (int i = 0; i < fill; ++i) {
            map.try_emplace(i, nullptr);
        }
        auto p = std::make_unique<int>(1);
        REQUIRE(!map.emplace(0, std::move(p)).second);
        REQUIRE(p); // NOLINT(bugprone-use-after-move,hicpp-invalid-access-moved)
        REQUIRE(!map.try_emplace(0, std::move(p)).second);
        REQUIRE(p); // NOLINT(bugprone-use-after-move,hicpp-invalid-access-moved)

        auto entries = std::vector<std::pair<int, std::unique_ptr<int>>>();
        entries.emplace_back(0, std::make_unique<int>(2));
        entries.emplace_back(1000, std::make_unique<int>(3));
        map.insert(std::make_move_iterator(entries.begin()), std::make_move_iterator(entries.end()));
        REQUIRE(entries[0].second);
        REQUIRE(!entries[1].second);
        REQUIRE(*map.at(1000) == 3);
    }
}

TEST_CASE("small_map_erase_with_pointer_like_keys") {
    // the iterators are pointers, which must not catch what is meant as a key
    auto numbers = ud::small_map<int, int>{{0, 1}, {2, 3}};
    REQUIRE(numbers.erase(0) == 1);
    REQUIRE(numbers.size() == 1);
    auto const next = numbers.erase(numbers.cbegin());
    REQUIRE(next == numbers.end());

    void* target = nullptr;
    auto pointers = ud::small_set<void*>();
    pointers.insert(nullptr);
    pointers.insert(static_cast<void*>(&target));
    REQUIRE(pointers.erase(&target) == 1); // void** is a key, though it converts to const_iterator
    REQUIRE(pointers.contains(nullptr));
    REQUIRE(pointers.erase(nullptr) == 1);
    REQUIRE(pointers.empty());
}

TEST_CASE("small_map_hash_throws_while_growing") {
    auto const name = [](int i) {
        return std::to_string(i) + std::string(20, 'x');
    };
    // from the block, and straight from inline, to the large table
    auto const check = [&](auto map, int& calls, int fill) {
        for (int i = 0; i < fill; ++i) {
            map.try_emplace(name(i), i);
        }
        for (int at = 0; at < fill; ++at) {
            calls = at;
            REQUIRE_THROWS_AS(map.try_emplace("new", 1), std::runtime_error);
            calls = -1;
            REQUIRE(map.size() == static_cast<std::size_t>(fill));
            for (int i = 0; i < fill; ++i) {
                REQUIRE(map.at(name(i)) == i);
            }
        }
        REQUIRE(map.try_emplace("new", 1).second);
        REQUIRE(map.size() == static_cast<std::size_t>(fill) + 1);
    };
    int calls = -1;
    check(ud::small_map<std::string, int, 4, throwing_hash>(0, throwing_hash{&calls}), calls, 32);
    check(ud::small_map<std::string, int, 40, throwing_hash>(0, throwing_hash{&calls}), calls, 40);
}

TEST_CASE("small_map_function_object_copy_throws") {
    int copies = -1;
    using small_t = ud::small_map<int, int, 4, throwing_copy>;
    static_assert(std::is_nothrow_move_constructible_v<small_t>);
    for (int at = 0; at < 6; ++at) {
        auto a = small_t(0, throwing_copy(&copies));
        auto b = small_t(0, throwing_copy(&copies));
        a[1] = 1;
        b[2] = 2;
        copies = at;
        try {
            a = b;
            copies = -1;
            REQUIRE(a == b);
        } catch (std::runtime_error const&) {
            copies = -1;
            REQUIRE(a.at(1) == 1);
        }
        REQUIRE(b.at(2) == 2);
    }
    // a move and a swap move the functions
    auto a = small_t(0, throwing_copy(&copies));
    a[1] = 1;
    copies = 0;
    auto b = std::move(a);
    a = std::move(b);
    a.swap(b); // NOLINT(bugprone-use-after-move,hicpp-invalid-access-moved)
    copies = -1;
    REQUIRE(b.at(1) == 1);
}

TEST_CASE_TEMPLATE("small_map_allocator_not_assignable", swaps_t, std::false_type, std::true_type) {
    using alloc_t = fixed_allocator<std::pair<int, int>, swaps_t>;
    using small_t = ud::small_map<int, int, 4, ud::hash<int>, std::equal_to<int>, alloc_t>;
    auto log = allocator_log();
    for (int fill_a : {0, 3, 10, 40}) {
        for (int fill_b : {0, 3, 10, 40}) {
            auto a = small_t(0, alloc_t(1, &log));
            auto b = small_t(0, alloc_t(2, &log));
            for (int i = 0; i < fill_a; ++i) {
                a[i] = i;
            }
            for (int i = 0; i < fill_b; ++i) {
                b[i] = -i;
            }
            auto const old_a = a;
            auto const old_b = b;
            a.swap(b);
            REQUIRE(a == old_b);
            REQUIRE(b == old_a);
            REQUIRE(a.get_allocator().id == (swaps_t::value ? 2 : 1));
            REQUIRE(b.get_allocator().id == (swaps_t::value ? 1 : 2));
            a = b;
            REQUIRE(a == old_a);
            b = old_b;
            a = std::move(b);
            REQUIRE(a == old_b);
            REQUIRE(a.get_allocator().id == (swaps_t::value ? 2 : 1));
            REQUIRE(b.get_allocator().id ==
                    (swaps_t::value ? 1 : 2)); // NOLINT(bugprone-use-after-move,hicpp-invalid-access-moved)
        }
    }
    REQUIRE(log.foreign == 0);
    REQUIRE(log.live == 0); // also for a type that has nothing to destroy
}

TEST_CASE("small_map_move_without_memory_leaves_the_source") {
    using alloc_t = fixed_allocator<std::pair<int, int>>;
    using small_t = ud::small_map<int, int, 4, seeded_hash, std::equal_to<int>, alloc_t>;
    auto log = allocator_log();
    for (int fill : {3, 20}) {
        for (int how = 0; how < 3; ++how) {
            auto a = small_t(0, seeded_hash(), {}, alloc_t(1, &log));
            for (int i = 0; i < fill; ++i) {
                a[i] = i;
            }
            auto b = small_t(0, seeded_hash{"other"}, {}, alloc_t(2, &log));
            b[1] = 2;
            auto const move = [&] {
                if (how == 0) {
                    b = std::move(a);
                } else if (how == 1) {
                    auto c = small_t(std::move(a), alloc_t(3, &log));
                } else {
                    b.swap(a);
                }
            };
            if (fill > 4) {
                log.until_throw = 0;
                REQUIRE_THROWS_AS(move(), std::bad_alloc);
                log.until_throw = -1;
            }
            if (how != 2 && fill > 4) {
                REQUIRE(a.size() == static_cast<std::size_t>(fill));
            }
            // the hash still is the one the elements were inserted with
            for (auto const* map : {&a, &b}) {
                for (auto const& entry : *map) {
                    REQUIRE(map->contains(entry.first));
                }
            }
        }
    }
    REQUIRE(log.foreign == 0);
    REQUIRE(log.live == 0);
}

TEST_CASE("small_set_move_of_an_element_throws") {
    // no half that moved-from keys are left in
    using alloc_t = fixed_allocator<throwing_move>;
    using small_t = ud::small_set<throwing_move, 4, throwing_move_hash, std::equal_to<throwing_move>, alloc_t>;
    auto log = allocator_log();
    int moves = -1;
    for (int fill : {4, 20}) {
        for (int at : {0, 2, 3}) {
            auto a = small_t(0, {}, {}, alloc_t(1, &log));
            auto b = small_t(0, {}, {}, alloc_t(2, &log));
            for (int i = 0; i < fill; ++i) {
                a.emplace(i, &moves);
            }
            b.emplace(1000, &moves);
            moves = at;
            REQUIRE_THROWS_AS(b = std::move(a), std::runtime_error);
            moves = -1;
            REQUIRE(a.empty()); // NOLINT(bugprone-use-after-move,hicpp-invalid-access-moved)
            REQUIRE(b.empty());
            REQUIRE(a.emplace(1, &moves).second);
            REQUIRE(b.emplace(1, &moves).second);
        }
    }
    REQUIRE(log.foreign == 0);
    REQUIRE(log.live == 0);
}

TEST_CASE("small_map_array_and_function_as_pointer_key") {
    // the key is the pointer made from the argument, not the argument
    static constexpr char text_a[] = "a"; // NOLINT(modernize-avoid-c-arrays)
    static constexpr char text_b[] = "b"; // NOLINT(modernize-avoid-c-arrays)
    for (int fill : {0, 10, 40}) {
        auto texts = ud::small_map<char const*, int>();
        auto functions = ud::small_map<void (*)(), int>();
        auto set = ud::small_set<char const*>();
        auto const fillers = std::vector<char>(static_cast<std::size_t>(fill));
        for (auto const& c : fillers) {
            texts.try_emplace(&c, 0);
            set.insert(&c);
        }
        for (int round = 0; round < 2; ++round) {
            REQUIRE(texts.emplace(text_a, 1).second == (round == 0));
            REQUIRE(texts.emplace(text_b, 2).second == (round == 0));
            REQUIRE(functions.emplace(function_a, 1).second == (round == 0));
            REQUIRE(functions.emplace(function_b, 2).second == (round == 0));
            REQUIRE(set.emplace(text_a).second == (round == 0));
            REQUIRE(set.insert(text_b).second == (round == 0));
        }
        REQUIRE(texts.at(text_a) == 1);
        REQUIRE(texts.at(text_b) == 2);
        REQUIRE(functions.at(&function_b) == 2);
        REQUIRE(set.contains(text_a));
        REQUIRE(set.contains(text_b));
    }
}

TEST_CASE("small_map_hints") {
    auto map = ud::small_map<int, int>();
    auto const entries = std::vector<std::pair<int, int>>{{1, 2}, {3, 4}, {1, 5}};
    std::copy(entries.begin(), entries.end(), std::inserter(map, map.begin()));
    REQUIRE(map == ud::small_map<int, int>{{1, 2}, {3, 4}});
    REQUIRE(map.emplace_hint(map.cend(), 5, 6)->second == 6);
    REQUIRE(map.insert(map.cbegin(), {5, 7})->second == 6);
}

TEST_CASE("small_map_equal_to_itself") {
    // as map: the same object, whatever its elements say
    auto map = ud::small_map<int, double>();
    map[1] = std::numeric_limits<double>::quiet_NaN();
    REQUIRE(map == map);
    auto copy = map;
    REQUIRE(copy != map);
}

TEST_CASE("small_map_constructors") {
    using small_t = ud::small_map<int, int>;
    auto const alloc = small_t::allocator_type();
    auto const hash = ud::hash<int>();
    auto const entries = std::vector<std::pair<int, int>>{{1, 2}, {3, 4}};
    auto const expected = small_t{{1, 2}, {3, 4}};
    REQUIRE(small_t(entries.begin(), entries.end()) == expected);
    REQUIRE(small_t(entries.begin(), entries.end(), 0, alloc) == expected);
    REQUIRE(small_t(entries.begin(), entries.end(), 0, hash, alloc) == expected);
    REQUIRE(small_t({{1, 2}, {3, 4}}, 0, alloc) == expected);
    REQUIRE(small_t({{1, 2}, {3, 4}}, 0, hash, alloc) == expected);
    REQUIRE(small_t(4, alloc).is_small());
    REQUIRE(!small_t(5, hash, alloc).is_small());
    REQUIRE(small_t(0, {}, {}, alloc).empty()); // not a range from 0 to {}
}
