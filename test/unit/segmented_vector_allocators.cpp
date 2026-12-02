#include <ankerl/unordered_dense.h>

#include <app/doctest.h>
#include <app/id_allocator.h>

#include <cstddef>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

// Allocator propagation in segmented_vector, from issue #104.
//
// std::allocator makes none of this observable: it is stateless, every instance compares equal, and
// is_always_equal is true, so every branch that depends on "are these two allocators the same" is
// dead. These two carry an id instead, so taking the wrong one shows up as a value rather than as
// undefined behaviour.
namespace {

// Propagates on nothing and instances differ, which is how std::pmr::polymorphic_allocator behaves
// -- the allocator this library supports and tests, and the reason issue #104's proposed
// static_assert(pocma) fix cannot be applied here.
template <typename Alloc>
using vec_of = ankerl::unordered_dense::segmented_vector<int, Alloc, sizeof(int) * 4>;

using sticky_vec = vec_of<test::id_allocator<int>>;
using copying_vec = vec_of<test::pocca_allocator<int>>;
using std_vec = vec_of<std::allocator<int>>;

template <typename Vec>
auto filled(int allocator_id, int count) -> Vec {
    auto vec = Vec(typename Vec::allocator_type(allocator_id));
    for (int i = 0; i < count; ++i) {
        vec.emplace_back(i);
    }
    return vec;
}

// Named for the vector rather than just `require_holds`, because test::require_holds in
// app/map_fixtures.h asks the same question of a map -- and these vectors carry a test::id_allocator,
// so ADL finds that one too. Two equally good candidates is an ambiguous call, which only appears
// once a unity build puts this file and a user of map_fixtures.h in one translation unit.
template <typename Vec>
void require_vector_holds(Vec const& vec, int count) {
    REQUIRE(vec.size() == static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) {
        REQUIRE(vec[static_cast<std::size_t>(i)] == i);
    }
}

template <typename Vec>
void check_copy_assign(int expected_allocator_id) {
    auto source = filled<Vec>(1, 10);
    auto target = filled<Vec>(2, 3);

    target = source;

    REQUIRE(target.get_allocator().m_id == expected_allocator_id);
    require_vector_holds(target, 10);
}

} // namespace

// Move assignment between allocators that neither propagate nor compare equal moves the elements
// one at a time, and that allocates. It was noexcept anyway, so running out of memory there
// terminated the process instead of throwing.
static_assert(std::is_nothrow_move_assignable_v<std_vec>);
static_assert(std::is_nothrow_move_assignable_v<ankerl::unordered_dense::segmented_vector<std::string>>);
static_assert(!std::is_nothrow_move_assignable_v<sticky_vec>);

// ... and the container built on it says the same thing, since that is what callers see.
using sticky_map = ankerl::unordered_dense::
    segmented_map<int, int, ankerl::unordered_dense::hash<int>, std::equal_to<int>, test::id_allocator<std::pair<int, int>>>;
static_assert(!std::is_nothrow_move_assignable_v<sticky_map>);
static_assert(std::is_nothrow_move_assignable_v<ankerl::unordered_dense::segmented_map<int, int>>);

TEST_CASE("segmented_vector_move_assign_keeps_its_own_allocator") {
    auto source = filled<sticky_vec>(1, 10);
    auto target = filled<sticky_vec>(2, 3);

    target = std::move(source);

    // Nothing propagates, so the target keeps the allocator it was built with. It used to adopt
    // the source's, which meant memory allocated from one arena was later freed through another.
    REQUIRE(target.get_allocator().m_id == 2);
    require_vector_holds(target, 10);
}

TEST_CASE("segmented_vector_move_assign_between_equal_allocators_steals") {
    auto source = filled<sticky_vec>(7, 10);
    auto target = filled<sticky_vec>(7, 3);

    target = std::move(source);

    REQUIRE(target.get_allocator().m_id == 7);
    require_vector_holds(target, 10);
    REQUIRE(source.empty()); // NOLINT(bugprone-use-after-move,clang-analyzer-cplusplus.Move)
}

TEST_CASE("segmented_vector_copy_construction_asks_the_allocator") {
    auto source = filled<sticky_vec>(5, 10);

    auto copy = source;

    // select_on_container_copy_construction defaults to handing back a copy, so this one inherits
    // the id. The copy constructor used to default construct its allocator and lose it.
    REQUIRE(copy.get_allocator().m_id == 5);
    require_vector_holds(copy, 10);
    require_vector_holds(source, 10);
}

TEST_CASE("segmented_vector_copy_construction_with_an_explicit_allocator") {
    auto source = filled<sticky_vec>(5, 10);

    auto copy = sticky_vec(source, test::id_allocator<int>(9));

    REQUIRE(copy.get_allocator().m_id == 9);
    require_vector_holds(copy, 10);
}

TEST_CASE("segmented_vector_copy_assign_propagates_only_when_asked") {
    // Named source, and not a temporary: assigning a prvalue would pick move assignment and stop
    // testing what the case is called.
    SUBCASE("without pocca the target keeps its allocator") {
        check_copy_assign<sticky_vec>(2);
    }

    SUBCASE("with pocca it takes the source's") {
        check_copy_assign<copying_vec>(1);
    }
}

TEST_CASE("segmented_vector_self_assignment_keeps_the_contents") {
    auto vec = filled<sticky_vec>(3, 10);

    auto& alias = vec;
    vec = alias;
    require_vector_holds(vec, 10);
    REQUIRE(vec.get_allocator().m_id == 3);
}

// Pins a fix that predates this change: the move constructor builds itself from other's allocator.
TEST_CASE("segmented_vector_move_construction_takes_the_source_allocator") {
    auto source = filled<sticky_vec>(4, 10);

    auto moved = std::move(source);

    REQUIRE(moved.get_allocator().m_id == 4);
    require_vector_holds(moved, 10);
}

// Self assignment has a second door. The copy above goes through operator=(segmented_vector const&);
// this is the move, which guards itself separately and has to, because the body it guards would
// clear the vector and then move its own blocks into itself. Nothing was reaching that guard: the
// table's own operator= checks `&other != this` first, so a self-move through a segmented_map never
// gets here, and only a segmented_vector used directly can.
TEST_CASE("segmented_vector_self_move_assignment_keeps_the_contents") {
    auto vec = filled<sticky_vec>(3, 10);

    // Through a pointer so that this is a self-move the compiler cannot see and warn about, which
    // is also the only way it happens in real code -- two references that turn out to be one.
    auto* alias = &vec;
    vec = std::move(*alias);

    require_vector_holds(vec, 10);
    REQUIRE(vec.get_allocator().m_id == 3);
}

// Taking over another vector's blocks means giving back the ones already held. Nothing checked
// that: every move-assignment test above asks what the target ended up holding, and a target that
// took the source's blocks without freeing its own answers all of those correctly while leaking
// every block it had.
//
// Counting rather than asserting a number of blocks, so this does not have to know how many
// elements fit in one.
namespace {

template <typename Vec>
auto filled_counting(int allocator_id, test::alloc_counts* counts, int count) -> Vec {
    auto vec = Vec(typename Vec::allocator_type(allocator_id, counts));
    for (int i = 0; i < count; ++i) {
        vec.emplace_back(i);
    }
    return vec;
}

} // namespace

TEST_CASE("segmented_vector_move_assign_frees_the_blocks_it_replaces") {
    auto counts = test::alloc_counts{};
    {
        // The same id, so the two compare equal and the blocks can be taken over -- which is the
        // branch that has something to give back first.
        auto source = filled_counting<sticky_vec>(7, &counts, 10);
        auto target = filled_counting<sticky_vec>(7, &counts, 12);
        REQUIRE(counts.allocations > 0);

        target = std::move(source);
        require_vector_holds(target, 10);
    }
    REQUIRE(counts.allocations == counts.deallocations);
}

#if ANKERL_UNORDERED_DENSE_HAS_EXCEPTIONS()

// #401: the copy constructors and the allocator-extended move constructor did not delegate, so when
// a copy or a move threw partway the destructor never ran, and the elements already made and the
// segments holding them leaked. A copy and a move that throw on request, counted, so the test sees
// every element the container made; the counting allocator sees every segment.
namespace {

struct sv_throwing {
    static inline int live = 0;
    static inline int throw_after = -1; // copies and moves until one throws; -1 never
    int value;

    explicit sv_throwing(int v)
        : value(v) {
        ++live;
    }
    sv_throwing(sv_throwing const& other)
        : value(other.value) {
        maybe_throw();
        ++live;
    }
    // NOLINTNEXTLINE(performance-noexcept-move-constructor,hicpp-noexcept-move,bugprone-exception-escape)
    sv_throwing(sv_throwing&& other) noexcept(false)
        : value(other.value) {
        maybe_throw();
        ++live;
    }
    auto operator=(sv_throwing const&) -> sv_throwing& = default;
    auto operator=(sv_throwing&&) -> sv_throwing& = default;
    ~sv_throwing() {
        --live;
    }

    static void maybe_throw() {
        if (throw_after >= 0 && throw_after-- == 0) {
            throw std::runtime_error("sv_throwing");
        }
    }
};

// four elements per segment, so ten are three segments
using sv_throwing_vec =
    ankerl::unordered_dense::segmented_vector<sv_throwing, test::id_allocator<sv_throwing>, sizeof(sv_throwing) * 4>;

// First thing in each test, so one that failed partway leaves nothing set for the next.
void reset_sv_throwing() {
    sv_throwing::live = 0;
    sv_throwing::throw_after = -1;
}

} // namespace

TEST_CASE("segmented_vector_constructors_that_throw_partway_leak_nothing") {
    reset_sv_throwing();
    auto counts = test::alloc_counts{};
    {
        auto source = sv_throwing_vec(test::id_allocator<sv_throwing>(1, &counts));
        for (int i = 0; i < 10; ++i) {
            source.emplace_back(i);
        }
        auto const outstanding = counts.allocations - counts.deallocations;
        for (int fail_at = 0; fail_at < 10; ++fail_at) {
            CAPTURE(fail_at);

            sv_throwing::throw_after = fail_at;
            REQUIRE_THROWS_AS(sv_throwing_vec{source}, std::runtime_error);
            REQUIRE(sv_throwing::live == 10);
            REQUIRE(counts.allocations - counts.deallocations == outstanding);

            sv_throwing::throw_after = fail_at;
            REQUIRE_THROWS_AS(sv_throwing_vec(source, test::id_allocator<sv_throwing>(2, &counts)), std::runtime_error);
            REQUIRE(sv_throwing::live == 10);
            REQUIRE(counts.allocations - counts.deallocations == outstanding);

            // A different allocator: the move goes element by element, and each one can throw.
            auto moved_from = source;
            auto const with_moved_from = counts.allocations - counts.deallocations;
            sv_throwing::throw_after = fail_at;
            REQUIRE_THROWS_AS(sv_throwing_vec(std::move(moved_from), test::id_allocator<sv_throwing>(2, &counts)),
                              std::runtime_error);
            REQUIRE(sv_throwing::live == 20); // source and moved_from; nothing of the half-made one
            REQUIRE(counts.allocations - counts.deallocations == with_moved_from);
        }
    }
    REQUIRE(sv_throwing::live == 0);
    REQUIRE(counts.allocations == counts.deallocations);
}

TEST_CASE("segmented_map_copy_that_throws_partway_leaks_nothing") {
    reset_sv_throwing();
    using pair_t = std::pair<int, sv_throwing>;
    using map_t = ankerl::unordered_dense::
        segmented_map<int, sv_throwing, ankerl::unordered_dense::hash<int>, std::equal_to<int>, test::id_allocator<pair_t>>;
    // 8 byte pairs, 512 to a 4 KB segment: three segments, and a throw in each of them
    constexpr int entries = 1500;
    static_assert(sizeof(pair_t) == 8);
    auto counts = test::alloc_counts{};
    {
        auto map = map_t(test::id_allocator<pair_t>(1, &counts));
        for (int i = 0; i < entries; ++i) {
            map.try_emplace(i, i);
        }
        auto const outstanding = counts.allocations - counts.deallocations;
        for (int fail_at : {0, 700, entries - 1}) {
            CAPTURE(fail_at);
            sv_throwing::throw_after = fail_at;
            REQUIRE_THROWS_AS(map_t{map}, std::runtime_error);
            REQUIRE(sv_throwing::live == entries);
            REQUIRE(counts.allocations - counts.deallocations == outstanding);
        }
    }
    REQUIRE(sv_throwing::live == 0);
    REQUIRE(counts.allocations == counts.deallocations);
}

#endif
