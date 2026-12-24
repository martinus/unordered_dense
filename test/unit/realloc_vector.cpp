#include <ankerl/realloc_vector.h>
#include <ankerl/unordered_dense.h>

#include <app/counting_allocator.h>
#include <app/doctest.h>

#include <algorithm> // for max
#include <array>
#include <cstddef>    // for size_t
#include <cstdint>    // for uint64_t
#include <functional> // for less, less_equal
#include <iterator>
#include <memory> // for unique_ptr, shared_ptr, weak_ptr
#include <new>    // for bad_alloc
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility> // for pair, move
#include <variant>
#include <vector>

#if defined(__linux__)
#    include <climits> // for PTHREAD_STACK_MIN
#    include <pthread.h>
#    include <sys/resource.h> // for setrlimit
#endif

// Two #if for clang's sanitizers: gcc 7's preprocessor rejects `defined(__has_feature) && ...`.
#if defined(__SANITIZE_ADDRESS__)
#    define RV_ASAN 1
#elif defined(__has_feature)
#    if __has_feature(address_sanitizer)
#        define RV_ASAN 1
#    endif
#endif
#if !defined(RV_ASAN)
#    define RV_ASAN 0
#endif
#if defined(__SANITIZE_THREAD__)
#    define RV_TSAN 1
#elif defined(__has_feature)
#    if __has_feature(thread_sanitizer)
#        define RV_TSAN 1
#    endif
#endif
#if !defined(RV_TSAN)
#    define RV_TSAN 0
#endif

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
static_assert(!ud::is_trivially_relocatable_v<counter::obj>);
static_assert(!ud::is_trivially_relocatable_v<std::pair<counter::obj, int>>);
// trivially copyable in every library, so the default rule takes it
static_assert(ud::is_trivially_relocatable_v<std::string_view>);

// The standard library types that are relocatable because of what they hold, and are not by the
// default rule: their move constructor or destructor is not trivial.
static_assert(!std::is_trivially_move_constructible_v<std::unique_ptr<int>>);
static_assert(ud::is_trivially_relocatable_v<std::unique_ptr<int>>);
static_assert(ud::is_trivially_relocatable_v<std::unique_ptr<int[]>>);
static_assert(ud::is_trivially_relocatable_v<std::shared_ptr<int>>);
static_assert(ud::is_trivially_relocatable_v<std::weak_ptr<std::string>>);
static_assert(ud::is_trivially_relocatable_v<std::tuple<>>);
static_assert(ud::is_trivially_relocatable_v<std::tuple<int, std::unique_ptr<int>, std::shared_ptr<int>>>);
static_assert(ud::is_trivially_relocatable_v<std::optional<std::unique_ptr<int>>>);
static_assert(ud::is_trivially_relocatable_v<std::variant<int, std::shared_ptr<int>>>);
static_assert(ud::is_trivially_relocatable_v<std::array<std::unique_ptr<int>, 3>>);
static_assert(ud::is_trivially_relocatable_v<std::pair<std::uint64_t, std::optional<std::tuple<std::shared_ptr<int>>>>>);
// one element that is not relocatable makes the whole not relocatable
static_assert(!ud::is_trivially_relocatable_v<std::tuple<int, counter::obj>>);
static_assert(!ud::is_trivially_relocatable_v<std::optional<counter::obj>>);
static_assert(!ud::is_trivially_relocatable_v<std::variant<int, counter::obj>>);
static_assert(!ud::is_trivially_relocatable_v<std::array<counter::obj, 2>>);
static_assert(!ud::is_trivially_relocatable_v<std::tuple<std::shared_ptr<int>, counter::obj>>);
// arrays: the element type of neither a container nor a pair; a class holding one is asked as a whole
static_assert(!ud::is_trivially_relocatable_v<int[1]>);

// std::vector and std::basic_string, what each library is expected to say, written out here and not
// read from the header's conditions. Neither depends on the element type, only on the allocator.
[[maybe_unused]] constexpr bool rv_asan = RV_ASAN != 0;
#if defined(_LIBCPP_VERSION)
// no leg builds libc++'s old debug mode; libc++ 19 to 21 say no to a string under ASan themselves
constexpr bool rv_vector_relocates = true;
constexpr bool rv_string_relocates = !rv_asan;
#elif defined(_MSVC_STL_VERSION)
// a meson debug build has _ITERATOR_DEBUG_LEVEL 2, a release build 0
constexpr bool rv_vector_relocates = _ITERATOR_DEBUG_LEVEL == 0;
constexpr bool rv_string_relocates = rv_vector_relocates && !rv_asan;
#elif defined(_GLIBCXX_DEBUG)
constexpr bool rv_vector_relocates = false;
constexpr bool rv_string_relocates = false;
#else
// libstdc++: a short string points into itself
constexpr bool rv_vector_relocates = true;
constexpr bool rv_string_relocates = false;
#endif
static_assert(ud::is_trivially_relocatable_v<std::allocator<int>>);
static_assert(ud::is_trivially_relocatable_v<std::vector<int>> == rv_vector_relocates);
static_assert(ud::is_trivially_relocatable_v<std::vector<counter::obj>> == rv_vector_relocates);
static_assert(ud::is_trivially_relocatable_v<std::vector<int, counting_allocator<int>>> == rv_vector_relocates);
static_assert(ud::is_trivially_relocatable_v<std::string> == rv_string_relocates);
static_assert(ud::is_trivially_relocatable_v<std::wstring> == rv_string_relocates);
static_assert(ud::is_trivially_relocatable_v<std::pair<std::string, std::vector<int>>> ==
              (rv_string_relocates && rv_vector_relocates));
#if defined(_LIBCPP_VERSION) && _LIBCPP_VERSION >= 190000
// libc++'s own answer, an independent check: never relocate what libc++ would not.
static_assert(!ud::is_trivially_relocatable_v<std::string> || std::__libcpp_is_trivially_relocatable<std::string>::value);
static_assert(!ud::is_trivially_relocatable_v<std::vector<int>> ||
              std::__libcpp_is_trivially_relocatable<std::vector<int>>::value);
#endif

// An allocator whose move is user-provided keeps its container from being relocated. Only named,
// never used, so it needs no allocate.
template <class T>
struct rv_allocator {
    using value_type = T;
    rv_allocator() = default;
    rv_allocator(rv_allocator const& /*other*/) noexcept {}
    rv_allocator(rv_allocator&& /*other*/) noexcept {}
    auto operator=(rv_allocator const&) noexcept -> rv_allocator& = default;
    auto operator=(rv_allocator&&) noexcept -> rv_allocator& = default;
    ~rv_allocator() = default;
};
static_assert(!ud::is_trivially_relocatable_v<std::vector<int, rv_allocator<int>>>);
static_assert(!ud::is_trivially_relocatable_v<std::basic_string<char, std::char_traits<char>, rv_allocator<char>>>);

// A deleter whose move is user-provided keeps its unique_ptr from being relocated; one held by
// reference is a pointer.
struct rv_deleter {
    rv_deleter() = default;
    rv_deleter(rv_deleter&& /*other*/) noexcept {}
    rv_deleter(rv_deleter const&) = default;
    auto operator=(rv_deleter&&) noexcept -> rv_deleter& = default;
    auto operator=(rv_deleter const&) -> rv_deleter& = default;
    ~rv_deleter() = default;
    void operator()(int* p) const noexcept {
        delete p; // NOLINT(cppcoreguidelines-owning-memory)
    }
};
static_assert(!ud::is_trivially_relocatable_v<rv_deleter>);
static_assert(!ud::is_trivially_relocatable_v<std::unique_ptr<int, rv_deleter>>);
static_assert(ud::is_trivially_relocatable_v<std::unique_ptr<int, rv_deleter&>>);

// folly's spelling: a member alias, honoured when it is std::true_type and ignored otherwise.
struct rv_folly_relocatable {
    using IsRelocatable = std::true_type;
    std::unique_ptr<int> p;
    rv_folly_relocatable() = default;
    rv_folly_relocatable(rv_folly_relocatable&& other) noexcept
        : p(std::move(other.p)) {}
    auto operator=(rv_folly_relocatable&&) noexcept -> rv_folly_relocatable& = default;
    ~rv_folly_relocatable() = default;
};
struct rv_folly_not_relocatable {
    using IsRelocatable = std::false_type;
    std::string s;
};
static_assert(ud::is_trivially_relocatable_v<rv_folly_relocatable>);
static_assert(ud::is_trivially_relocatable_v<std::pair<std::uint64_t, rv_folly_relocatable>>);
static_assert(!ud::is_trivially_relocatable_v<rv_folly_not_relocatable>);
static_assert(ud::is_trivially_relocatable_v<ud::realloc_vector<std::string>>);
static_assert(ud::is_trivially_relocatable_v<std::pair<int, ud::realloc_vector<int>>>);

static_assert(std::is_nothrow_move_constructible_v<ud::realloc_vector<std::string>>);
static_assert(std::is_nothrow_move_assignable_v<ud::realloc_vector<std::string>>);
static_assert(std::is_nothrow_swappable_v<ud::realloc_vector<std::string>>);

using rv_map_t = ud::realloc_map<std::uint64_t, std::uint64_t>;
using rv_set_t = ud::realloc_set<std::uint64_t>;
static_assert(std::is_same_v<rv_map_t::value_container_type, ud::realloc_vector<rv_pair_u64>>);
static_assert(std::is_same_v<rv_set_t::value_container_type, ud::realloc_vector<std::uint64_t>>);
static_assert(std::is_same_v<rv_map_t::iterator, ud::realloc_vector<rv_pair_u64>::iterator>);
// A class, as std::vector's iterator is, and not a pointer: a pointer converts to bool and to
// void const*, which made try_emplace(hint, key, value) ambiguous for such keys (see
// realloc_map_try_emplace_with_a_hint_and_a_pointer_key).
static_assert(std::is_class_v<rv_map_t::iterator>);
static_assert(std::is_same_v<std::iterator_traits<rv_map_t::iterator>::iterator_category, std::random_access_iterator_tag>);
static_assert(std::is_convertible_v<rv_map_t::iterator, rv_map_t::const_iterator>);
static_assert(!std::is_convertible_v<rv_map_t::const_iterator, rv_map_t::iterator>);
static_assert(!std::is_convertible_v<rv_map_t::iterator, bool>);
static_assert(std::is_nothrow_default_constructible_v<rv_map_t::iterator>);
#if defined(__cpp_lib_ranges)
static_assert(std::contiguous_iterator<rv_map_t::iterator>);
static_assert(std::contiguous_iterator<rv_map_t::const_iterator>);
#endif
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
static_assert(!ud::is_trivially_relocatable_v<std::pair<std::uint64_t, counter::obj>>);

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

// Neither relocatable nor copyable, with a move that throws on request: the one type for which
// std::vector, and this container, can only give the basic guarantee.
struct rv_throwing_move {
    static inline int live = 0;
    static inline int moves_until_throw = -1;
    int value;

    explicit rv_throwing_move(int v)
        : value(v) {
        ++live;
    }
    rv_throwing_move(rv_throwing_move const&) = delete;
    // NOLINTNEXTLINE(performance-noexcept-move-constructor,hicpp-noexcept-move,bugprone-exception-escape)
    rv_throwing_move(rv_throwing_move&& other) noexcept(false)
        : value(other.value) {
        if (moves_until_throw >= 0 && moves_until_throw-- == 0) {
            throw std::runtime_error("move");
        }
        ++live;
    }
    auto operator=(rv_throwing_move const&) -> rv_throwing_move& = delete;
    // NOLINTNEXTLINE(performance-noexcept-move-constructor,hicpp-noexcept-move)
    auto operator=(rv_throwing_move&&) noexcept(false) -> rv_throwing_move& = default;
    ~rv_throwing_move() {
        --live;
    }
};

static_assert(!ud::is_trivially_relocatable_v<rv_throwing_move>);

// Declared relocatable below, with a move constructor that always throws: the growth must never
// call it, since nothing after the realloc may throw.
struct rv_relocatable_throwing_move {
    static inline int live = 0;
    int value;

    explicit rv_relocatable_throwing_move(int v)
        : value(v) {
        ++live;
    }
    // NOLINTNEXTLINE(performance-noexcept-move-constructor,hicpp-noexcept-move,bugprone-exception-escape)
    rv_relocatable_throwing_move(rv_relocatable_throwing_move&& other) noexcept(false)
        : value(other.value) {
        throw std::runtime_error("move");
    }
    rv_relocatable_throwing_move(rv_relocatable_throwing_move const&) = delete;
    auto operator=(rv_relocatable_throwing_move&&) -> rv_relocatable_throwing_move& = delete;
    auto operator=(rv_relocatable_throwing_move const&) -> rv_relocatable_throwing_move& = delete;
    ~rv_relocatable_throwing_move() {
        --live;
    }
};

#endif

} // namespace

#if ANKERL_UNORDERED_DENSE_HAS_EXCEPTIONS()
template <>
struct ankerl::unordered_dense::is_trivially_relocatable<rv_relocatable_throwing_move> : std::true_type {};
#endif

namespace {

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

// ASan and TSan abort on an allocation this size unless allocator_may_return_null is set, and a
// 32-bit process might get the 2 GB it asks for.
#    if RV_ASAN || RV_TSAN
#        define RV_HUGE_ALLOCATION_FAILS 0
#    else
#        define RV_HUGE_ALLOCATION_FAILS (SIZE_MAX > UINT32_MAX)
#    endif

#    if RV_HUGE_ALLOCATION_FAILS
// realloc returning null (relocatable) and malloc returning null (not): bad_alloc, and the
// container as it was.
TEST_CASE("realloc_vector_out_of_memory_changes_nothing") {
    auto v = ud::realloc_vector<rv_pair_u64>();
    for (std::uint64_t i = 0; i < 3; ++i) {
        v.emplace_back(i, i);
    }
    auto const* data = v.data();
    auto const capacity = v.capacity();
    REQUIRE_THROWS_AS(v.reserve(v.max_size()), std::bad_alloc);
    REQUIRE(v.data() == data);
    REQUIRE(v.capacity() == capacity);
    REQUIRE(v.size() == 3);
    REQUIRE(v[2] == rv_pair_u64(2, 2));

    auto s = ud::realloc_vector<std::string>();
    s.emplace_back(std::size_t{100}, 'x');
    auto const* sdata = s.data();
    REQUIRE_THROWS_AS(s.reserve(s.max_size()), std::bad_alloc);
    REQUIRE(s.data() == sdata);
    REQUIRE(s.size() == 1);
    REQUIRE(s[0] == std::string(100, 'x'));
}
#    endif

TEST_CASE("realloc_vector_a_throw_with_room_left_changes_nothing") {
    auto v = ud::realloc_vector<rv_checked>();
    v.reserve(4);
    v.emplace_back(1);
    auto const* data = v.data();
    REQUIRE_THROWS_AS(v.emplace_back(-1), std::invalid_argument);
    REQUIRE(v.size() == 1);
    REQUIRE(v.capacity() == 4);
    REQUIRE(v.data() == data);

    REQUIRE(rv_throwing_copy::live == 0);
    {
        auto s = ud::realloc_vector<rv_throwing_copy>();
        s.reserve(4);
        s.emplace_back(1);
        auto const extra = rv_throwing_copy(2);
        rv_throwing_copy::copies_until_throw = 0;
        REQUIRE_THROWS_AS(s.push_back(extra), std::runtime_error);
        rv_throwing_copy::copies_until_throw = -1;
        REQUIRE(s.size() == 1);
        REQUIRE(s.capacity() == 4);
        REQUIRE(rv_throwing_copy::live == 2);
    }
    REQUIRE(rv_throwing_copy::live == 0);
}

// The copy constructor delegates, so its destructor runs when a copy throws halfway: no element and
// no block may leak (ASan), and copy assignment leaves the target as it was.
TEST_CASE("realloc_vector_a_throwing_copy_while_copying_the_container") {
    REQUIRE(rv_throwing_copy::live == 0);
    {
        auto v = ud::realloc_vector<rv_throwing_copy>();
        for (int i = 0; i < 8; ++i) {
            v.emplace_back(i);
        }
        auto w = ud::realloc_vector<rv_throwing_copy>();
        for (int i = 0; i < 3; ++i) {
            w.emplace_back(100 + i);
        }
        auto const* w_data = w.data();
        for (int fail_at = 0; fail_at < 8; ++fail_at) {
            rv_throwing_copy::copies_until_throw = fail_at;
            REQUIRE_THROWS_AS(ud::realloc_vector<rv_throwing_copy>{v}, std::runtime_error);
            REQUIRE(rv_throwing_copy::live == 11);

            rv_throwing_copy::copies_until_throw = fail_at;
            REQUIRE_THROWS_AS(w = v, std::runtime_error);
            REQUIRE(w.size() == 3);
            REQUIRE(w.data() == w_data);
            REQUIRE(w[2].value == 102);
            REQUIRE(rv_throwing_copy::live == 11);

            // assign gives the basic guarantee, as std::vector's: valid, and here empty
            auto a = w;
            rv_throwing_copy::copies_until_throw = fail_at;
            REQUIRE_THROWS_AS(a.assign(v.begin(), v.end()), std::runtime_error);
            REQUIRE(a.empty());
            REQUIRE(rv_throwing_copy::live == 11);
        }
        rv_throwing_copy::copies_until_throw = -1;
    }
    REQUIRE(rv_throwing_copy::live == 0);
}

TEST_CASE("realloc_vector_a_throwing_copy_in_shrink_to_fit_changes_nothing") {
    REQUIRE(rv_throwing_copy::live == 0);
    {
        auto v = ud::realloc_vector<rv_throwing_copy>();
        for (int i = 0; i < 9; ++i) {
            v.emplace_back(i);
        }
        REQUIRE(v.capacity() == 16);
        auto const* data = v.data();
        rv_throwing_copy::copies_until_throw = 4;
        REQUIRE_THROWS_AS(v.shrink_to_fit(), std::runtime_error);
        rv_throwing_copy::copies_until_throw = -1;
        REQUIRE(v.capacity() == 16);
        REQUIRE(v.data() == data);
        REQUIRE(v[8].value == 8);
        REQUIRE(rv_throwing_copy::live == 9);
    }
    REQUIRE(rv_throwing_copy::live == 0);
}

// The basic guarantee: the moved-from elements stay, size and capacity do not change, nothing leaks.
TEST_CASE("realloc_vector_a_throwing_move_of_a_move_only_type") {
    REQUIRE(rv_throwing_move::live == 0);
    {
        auto v = ud::realloc_vector<rv_throwing_move>();
        for (int i = 0; i < 8; ++i) {
            v.emplace_back(i);
        }
        auto const* data = v.data();
        for (int fail_at = 0; fail_at < 8; ++fail_at) {
            rv_throwing_move::moves_until_throw = fail_at;
            REQUIRE_THROWS_AS(v.emplace_back(100), std::runtime_error);
            REQUIRE(v.size() == 8);
            REQUIRE(v.capacity() == 8);
            REQUIRE(v.data() == data);
            REQUIRE(rv_throwing_move::live == 8);
        }
        rv_throwing_move::moves_until_throw = -1;
        v.emplace_back(8);
        REQUIRE(v.size() == 9);
        REQUIRE(rv_throwing_move::live == 9);
    }
    REQUIRE(rv_throwing_move::live == 0);
}

TEST_CASE("realloc_vector_grows_a_declared_type_without_its_move_constructor") {
    REQUIRE(rv_relocatable_throwing_move::live == 0);
    {
        auto v = ud::realloc_vector<rv_relocatable_throwing_move>();
        for (int i = 0; i < 300; ++i) {
            v.emplace_back(i); // 9 growths, each would throw if it moved the new element
        }
        REQUIRE(v.size() == 300);
        REQUIRE(rv_relocatable_throwing_move::live == 300);
        for (int i = 0; i < 300; ++i) {
            REQUIRE(v[static_cast<std::size_t>(i)].value == i);
        }
        v.shrink_to_fit();
        v.reserve(1000);
        REQUIRE(v[299].value == 299);
        REQUIRE(rv_relocatable_throwing_move::live == 300);
    }
    REQUIRE(rv_relocatable_throwing_move::live == 0);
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

TEST_CASE("realloc_map_relocates_standard_library_owners") {
    // Each value owns heap memory through a smart pointer in a composite, so a relocation that ran a
    // destructor at the old address, or one too few, is a double free or a leak under ASan, and a
    // shared_ptr's count shows it everywhere.
    using value_t =
        std::tuple<std::unique_ptr<int>, std::optional<std::shared_ptr<int>>, std::variant<int, std::weak_ptr<int>>>;
    static_assert(ud::is_trivially_relocatable_v<std::pair<std::uint64_t, value_t>>);
    auto shared = std::make_shared<int>(42);
    {
        auto map = ud::realloc_map<std::uint64_t, value_t>();
        for (int i = 0; i < 5000; ++i) {
            map.try_emplace(static_cast<std::uint64_t>(i),
                            std::make_unique<int>(i),
                            std::optional<std::shared_ptr<int>>(shared),
                            std::variant<int, std::weak_ptr<int>>(std::weak_ptr<int>(shared)));
        }
        REQUIRE(shared.use_count() == 5001);
        for (int i = 0; i < 5000; i += 3) {
            REQUIRE(map.erase(static_cast<std::uint64_t>(i)) == 1);
        }
        REQUIRE(shared.use_count() == static_cast<long>(map.size()) + 1);
        for (auto const& [k, v] : map) {
            REQUIRE(*std::get<0>(v) == static_cast<int>(k));
            REQUIRE(std::get<1>(v)->get() == shared.get());
            REQUIRE(std::get<1>(std::get<2>(v)).lock() == shared);
        }
    }
    REQUIRE(shared.use_count() == 1);
}

// What keeps libstdc++'s std::string out: a short one keeps its characters inside the object.
TEST_CASE("realloc_vector_libstdcxx_string_points_into_itself") {
#if defined(__GLIBCXX__) && _GLIBCXX_USE_CXX11_ABI
    auto const s = std::string("short");
    auto const* obj = static_cast<char const*>(static_cast<void const*>(&s));
    REQUIRE(std::less_equal<>()(obj, s.data()));
    REQUIRE(std::less<>()(s.data(), obj + sizeof(s))); // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
    REQUIRE_FALSE(ud::is_trivially_relocatable_v<std::string>);
#endif
}

TEST_CASE("realloc_map_relocates_strings_and_vectors") {
    // Short keys sit inside the string object and long ones on the heap; each value's vector holds
    // its own key's length. Where the library's string or vector is relocatable (see the
    // static_asserts at the top) the growth copies them by bytes, a relocation that ran a destructor
    // or missed one is a double free or a leak under ASan, and a string that pointed into itself
    // reads garbage.
    auto key_of = [](int i) {
        return i % 2 == 0 ? std::to_string(i) : std::string(40, 'k') + std::to_string(i);
    };
    auto counts = counts_for_allocator();
    {
        using vec_t = std::vector<int, counting_allocator<int>>;
        auto map = ud::realloc_map<std::string, vec_t>();
        for (int i = 0; i < 5000; ++i) {
            auto key = key_of(i);
            auto const n = key.size();
            map.try_emplace(std::move(key), n, i, vec_t::allocator_type(&counts));
        }
        for (int i = 0; i < 5000; i += 3) {
            REQUIRE(map.erase(key_of(i)) == 1);
        }
        REQUIRE(map.size() == 3333);
        for (int i = 0; i < 5000; ++i) {
            auto it = map.find(key_of(i));
            if (i % 3 == 0) {
                REQUIRE(it == map.end());
                continue;
            }
            REQUIRE(it != map.end());
            REQUIRE(it->second.size() == it->first.size());
            REQUIRE(it->second.front() == i);
            REQUIRE(it->second.back() == i);
        }
    }
    // every byte handed back exactly once: a relocation that destroyed a vector twice or not at all
    // leaves this off zero. Not a count of calls: MSVC's iterator debugging allocates a proxy through
    // the same allocator, also on a move.
    REQUIRE(counts.size() >= 2 * 5000);
    REQUIRE(counts.outstanding_bytes() == 0);
}

TEST_CASE("realloc_vector_relocates_a_folly_declared_type") {
    auto v = ud::realloc_vector<rv_folly_relocatable>();
    for (int i = 0; i < 1000; ++i) {
        v.emplace_back().p = std::make_unique<int>(i);
    }
    for (int i = 0; i < 1000; ++i) {
        REQUIRE(*v[static_cast<std::size_t>(i)].p == i);
    }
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

TEST_CASE("realloc_map_try_emplace_with_a_hint_and_a_pointer_key") {
    int a = 0;
    int b = 0;
    auto m = ud::realloc_map<void const*, int>();
    m.try_emplace(&a, 1);
    m.try_emplace(m.find(&a), &b, 2); // did not compile while the iterator was a pointer
    REQUIRE(m.size() == 2);
    REQUIRE(m.at(&b) == 2);

    auto flags = ud::realloc_map<bool, int>();
    flags.try_emplace(flags.end(), true, 3);
    REQUIRE(flags.at(true) == 3);
}

TEST_CASE("realloc_vector_iterators") {
    auto v = ud::realloc_vector<int>();
    for (int i = 0; i < 10; ++i) {
        v.push_back(i);
    }
    auto it = v.begin();
    ud::realloc_vector<int>::const_iterator cit = it; // iterator to const_iterator
    REQUIRE(cit == it);
    REQUIRE(it == cit);
    REQUIRE(v.end() - v.cbegin() == 10);
    REQUIRE(v.cend() - v.begin() == 10);
    it += 3;
    REQUIRE(*it == 3);
    REQUIRE(it[2] == 5);
    REQUIRE(*(it + 1) == 4);
    REQUIRE(*(1 + it) == 4);
    REQUIRE(*(it - 1) == 2);
    REQUIRE(*it++ == 3);
    REQUIRE(*it-- == 4);
    REQUIRE(*--it == 2);
    REQUIRE(*++it == 3);
    REQUIRE(cit < it);
    REQUIRE(it > cit);
    REQUIRE(cit <= it);
    REQUIRE(it >= cit);
    REQUIRE(it != cit);
    *it = 30;
    REQUIRE(v[3] == 30);

    auto pairs = ud::realloc_vector<rv_pair_u64>();
    pairs.emplace_back(1, 2);
    REQUIRE(pairs.begin()->second == 2);
    REQUIRE(std::distance(pairs.begin(), pairs.end()) == 1);
    REQUIRE(ud::realloc_vector<int>::iterator() == ud::realloc_vector<int>::iterator());
}

#if defined(__linux__)

// A megabyte, relocatable: the growth must not put it on the stack, which a thread's stack does not
// have room for (std::vector builds the new element in the new block and never does).
struct rv_big {
    std::array<unsigned char, std::size_t{1} << 20U> bytes;
    explicit rv_big(int v)
        : bytes{} {
        bytes.front() = static_cast<unsigned char>(v);
        bytes.back() = static_cast<unsigned char>(v);
    }
};
static_assert(ud::is_trivially_relocatable_v<rv_big>);

TEST_CASE("realloc_vector_grows_a_large_element_on_a_small_stack") {
    struct result {
        bool ok = false;
    };
    auto grow = [](void* arg) -> void* {
        auto v = ud::realloc_vector<rv_big>();
        for (int i = 0; i < 5; ++i) {
            v.emplace_back(i); // four growths
        }
        static_cast<result*>(arg)->ok =
            v.size() == 5 && v[4].bytes.front() == 4 && v[4].bytes.back() == 4 && v[0].bytes.back() == 0;
        return nullptr;
    };
    auto attr = pthread_attr_t{};
    REQUIRE(pthread_attr_init(&attr) == 0);
    // 128 KB, musl's default thread stack and an eighth of the element
    REQUIRE(pthread_attr_setstacksize(&attr, std::max(static_cast<std::size_t>(PTHREAD_STACK_MIN), std::size_t{128} << 10U)) ==
            0);
    auto r = result();
    auto thread = pthread_t{};
    REQUIRE(pthread_create(&thread, &attr, grow, &r) == 0);
    REQUIRE(pthread_join(thread, nullptr) == 0);
    pthread_attr_destroy(&attr);
    REQUIRE(r.ok);
}

#endif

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

namespace {

// relocatable, moved without a throw, but its assignment may throw
struct rv_assignment_may_throw {
    using IsRelocatable = std::true_type;

    std::unique_ptr<int> m_ptr;

    explicit rv_assignment_may_throw(int i)
        : m_ptr(std::make_unique<int>(i)) {}
    rv_assignment_may_throw(rv_assignment_may_throw&& other) noexcept
        : m_ptr(std::move(other.m_ptr)) {}
    rv_assignment_may_throw(rv_assignment_may_throw const&) = delete;
    auto operator=(rv_assignment_may_throw const&) -> rv_assignment_may_throw& = delete;
    // NOLINTNEXTLINE(cppcoreguidelines-noexcept-move-operations,hicpp-noexcept-move,performance-noexcept-move-constructor)
    auto operator=(rv_assignment_may_throw&& other) -> rv_assignment_may_throw& {
        m_ptr = std::move(other.m_ptr);
        return *this;
    }
    ~rv_assignment_may_throw() = default;
};

// takes its own address only through std::addressof
struct rv_overloaded_address {
    std::uint64_t m_value;
    // NOLINTNEXTLINE(google-runtime-operator)
    auto operator&() const -> rv_overloaded_address* {
        return nullptr;
    }
};

} // namespace

TEST_CASE("realloc_vector_grows_a_type_that_overloads_the_address_operator") {
    auto v = ud::realloc_vector<rv_overloaded_address>();
    for (std::uint64_t i = 0; i < 100; ++i) {
        v.emplace_back(rv_overloaded_address{i});
        v.push_back(v[0]);
    }
    REQUIRE(v.size() == 200);
    for (std::size_t i = 0; i < 100; ++i) {
        REQUIRE(v[2 * i].m_value == i);
        REQUIRE(v[2 * i + 1].m_value == 0);
    }
}

TEST_CASE("realloc_vector_moves_its_own_element_while_it_grows") {
    for (std::size_t from = 0; from < 40; ++from) {
        auto v = ud::realloc_vector<rv_assignment_may_throw>();
        for (int i = 0; i < 40 || v.size() < v.capacity(); ++i) {
            v.emplace_back(i);
        }
        auto const size = v.size();
        v.emplace_back(std::move(v[from])); // moves the whole block
        REQUIRE(v.size() == size + 1);
        REQUIRE(!v[from].m_ptr);
        REQUIRE(*v.back().m_ptr == static_cast<int>(from));
    }
}

#if defined(__linux__) && !RV_ASAN && !RV_TSAN && ANKERL_UNORDERED_DENSE_HAS_EXCEPTIONS()
namespace {

// No more address space for the process while this lives, so a realloc of a big block fails.
class rv_no_more_memory {
    struct rlimit m_old{};

public:
    rv_no_more_memory() {
        REQUIRE(0 == ::getrlimit(RLIMIT_AS, &m_old));
        auto limit = m_old;
        limit.rlim_cur = 1;
        REQUIRE(0 == ::setrlimit(RLIMIT_AS, &limit));
    }
    ~rv_no_more_memory() {
        ::setrlimit(RLIMIT_AS, &m_old);
    }
    rv_no_more_memory(rv_no_more_memory const&) = delete;
    rv_no_more_memory(rv_no_more_memory&&) = delete;
    auto operator=(rv_no_more_memory const&) -> rv_no_more_memory& = delete;
    auto operator=(rv_no_more_memory&&) -> rv_no_more_memory& = delete;
};

} // namespace

// The source kept the element, but emptied: with the key gone too it could equal one still there.
TEST_CASE("realloc_map_merge_out_of_memory_leaves_the_element_in_the_source") {
    // Big enough for the block to be an mmap of its own: a smaller one may fit into freed heap.
    struct padded : rv_assignment_may_throw {
        using rv_assignment_may_throw::rv_assignment_may_throw;
        std::array<std::uint64_t, 28> m_padding{};
    };
    using map_t = ud::realloc_map<int, padded>;
    static_assert(!std::is_nothrow_move_assignable_v<map_t::value_type>);
    static_assert(std::is_nothrow_move_constructible_v<map_t::value_type>);
    auto target = map_t();
    auto next = 0;
    while (target.size() < 200000 || target.size() < target.values().capacity()) {
        target.try_emplace(next, next);
        ++next;
    }
    auto source = map_t();
    for (int i = 0; i < 5; ++i) {
        source.try_emplace(next + i, next + i);
    }
    auto threw = false;
    try {
        auto const no_memory = rv_no_more_memory();
        target.merge(source);
    } catch (std::bad_alloc const&) {
        threw = true;
    }
    if (!threw) {
        MESSAGE("no RLIMIT_AS here (qemu's user mode ignores it), so nothing was tested");
        return;
    }
    REQUIRE(source.size() == 5);
    REQUIRE(target.size() == static_cast<std::size_t>(next));
    for (int i = 0; i < 5; ++i) {
        auto it = source.find(next + i);
        REQUIRE(it != source.end());
        REQUIRE(it->second.m_ptr);
        REQUIRE(*it->second.m_ptr == next + i);
    }
}
#endif
