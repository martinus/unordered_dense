#include <ankerl/unordered_dense.h>
#include <app/counter.h>
#include <app/counting_allocator.h>

#include <app/doctest.h>

#include <cstddef>
#include <cstdint>
#include <third-party/nanobench.h>

#include <algorithm>
#include <deque>
#include <iterator>
#include <limits>
#include <memory>
#include <new>
#include <numeric>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>

TEST_CASE("segmented_vector") {
    counter counts;
    INFO(counts);
    {
        auto vec = ankerl::unordered_dense::segmented_vector<counter::obj>();
        for (size_t i = 0; i < 1000; ++i) {
            vec.emplace_back(i, counts);
            REQUIRE(i + 1 == counts.ctor());
        }
        REQUIRE(0 == counts.move_ctor());
        REQUIRE(0 == counts.move_assign());
        counts("before dtor");
        REQUIRE(counts.data() == counter::data_t{1000, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0});
    }
    counts.check_all_done();
    REQUIRE(0 == counts.move_ctor());
    counts("done");
    REQUIRE(counts.data() == counter::data_t{1000, 0, 0, 1000, 0, 0, 0, 0, 0, 0, 0, 0, 0});
}

TEST_CASE("segmented_vector_capacity") {
    counter counts;
    INFO(counts);
    auto vec =
        ankerl::unordered_dense::segmented_vector<counter::obj, std::allocator<counter::obj>, sizeof(counter::obj) * 4>();
    REQUIRE(0 == vec.capacity());
    for (size_t i = 0; i < 50; ++i) {
        REQUIRE(i == vec.size());
        vec.emplace_back(i, counts);
        REQUIRE(i + 1 == vec.size());
        REQUIRE(vec.capacity() >= vec.size());
        REQUIRE(0 == vec.capacity() % 4);
    }
}

TEST_CASE("segmented_vector_idx") {
    counter counts;
    INFO(counts);
    auto vec =
        ankerl::unordered_dense::segmented_vector<counter::obj, std::allocator<counter::obj>, sizeof(counter::obj) * 4>();
    REQUIRE(0 == vec.capacity());
    for (size_t i = 0; i < 50; ++i) {
        vec.emplace_back(i, counts);
    }

    for (size_t i = 0; i < vec.size(); ++i) {
        REQUIRE(i == vec[i].get());
    }
}

TEST_CASE("segmented_vector_iterate") {
    counter counts;
    INFO(counts);
    auto vec =
        ankerl::unordered_dense::segmented_vector<counter::obj, std::allocator<counter::obj>, sizeof(counter::obj) * 4>();
    for (size_t i = 0; i < 50; ++i) {
        auto it = vec.begin();
        auto end = vec.end();

        REQUIRE(std::distance(it, end) == static_cast<std::ptrdiff_t>(vec.size()));
        size_t j = 0;
        while (it != end) {
            REQUIRE(it->get() == j);
            ++it;
            ++j;
        }
        vec.emplace_back(i, counts);
    }
}

TEST_CASE("segmented_vector_reserve") {
    auto counts = counts_for_allocator{};
    auto vec = ankerl::unordered_dense::segmented_vector<int, counting_allocator<int>, sizeof(int) * 16>(&counts);

    REQUIRE(0 == vec.capacity());
    REQUIRE(counts.size() < 2);
    vec.reserve(1100);
    REQUIRE(counts.size() > 63);
    counts.reset();
    REQUIRE(counts.size() == 0);
    REQUIRE(1104 == vec.capacity());

    for (size_t i = 0; i < vec.capacity(); ++i) {
        vec.emplace_back(0);
    }
    REQUIRE(counts.size() == 0);
    vec.emplace_back(123);

    // 3: 2 for std::vector<T*> reallocates, 1 for the new segment
    REQUIRE(counts.size() == 3);
}

// PR #188. Growing one segment at a time used to call m_blocks.reserve(size + 1), which
// std::vector takes literally: the new capacity is exactly size + 1, so the next segment
// reallocated the pointer array again, and every segment paid for copying every pointer before
// it. Quadratic overall, and slow enough to notice from a plain insert loop once the map held a
// few million elements. The index has to keep growing geometrically, the way push_back would
// have grown it.
TEST_CASE("segmented_vector_grows_the_block_index_geometrically") {
    auto counts = counts_for_allocator{};
    auto vec = ankerl::unordered_dense::segmented_vector<int, counting_allocator<int>, sizeof(int) * 16>(&counts);

    static constexpr auto num_blocks = size_t{256};
    static constexpr auto elements_per_block = size_t{16};
    for (size_t i = 0; i < num_blocks * elements_per_block; ++i) {
        vec.emplace_back(static_cast<int>(i));
    }

    // One allocation per segment is the unavoidable part. Doubling adds an allocate/deallocate
    // pair each of the log2(num_blocks) + 1 times the index grows, and the slack covers a
    // standard library that takes an extra allocation per container (MSVC's debug iterators do).
    // The reserve(size + 1) version reallocated the index for every segment and lands near
    // 3 * num_blocks events, far past this bound.
    REQUIRE(counts.size() <= num_blocks + 64);

    for (size_t i = 0; i < vec.size(); ++i) {
        REQUIRE(vec[i] == static_cast<int>(i));
    }
}

TEST_CASE("segmented_vector_resize") {
    auto counts = counts_for_allocator{};
    auto vec = ankerl::unordered_dense::segmented_vector<int, counting_allocator<int>, sizeof(int) * 16>(&counts);

    REQUIRE(vec.size() == 0);
    REQUIRE(vec.capacity() == 0);
    REQUIRE(counts.size() < 2);

    // noop resize
    vec.resize(0);
    REQUIRE(vec.size() == 0);
    REQUIRE(vec.capacity() == 0);
    REQUIRE(counts.size() < 2);

    // size-increase resize
    vec.resize(1100);
    REQUIRE(vec.size() == 1100);
    REQUIRE(vec.capacity() == 1104);
    REQUIRE(counts.size() > 63);
    counts.reset();
    for (size_t ix = 0; ix < 1100; ++ix) {
        REQUIRE(vec[ix] == 0);
    }

    // size-decrease resize
    vec.resize(500);
    REQUIRE(vec.size() == 500);
    REQUIRE(vec.capacity() == 1104);
    REQUIRE(counts.size() == 0);

    for (size_t ix = 0; ix < 500; ++ix) {
        REQUIRE(vec[ix] == 0);
    }

    // noop resize
    vec.resize(500, 123);
    REQUIRE(vec.size() == 500);
    REQUIRE(vec.capacity() == 1104);
    REQUIRE(counts.size() == 0);

    for (size_t ix = 0; ix < 500; ++ix) {
        REQUIRE(vec[ix] == 0);
    }

    // size-increase resize (no alloc)
    vec.resize(1100, 123);
    REQUIRE(vec.size() == 1100);
    REQUIRE(vec.capacity() == 1104);
    REQUIRE(counts.size() == 0);

    for (size_t ix = 0; ix < 500; ++ix) {
        REQUIRE(vec[ix] == 0);
    }
    for (size_t ix = 500; ix < 1100; ++ix) {
        REQUIRE(vec[ix] == 123);
    }

    // size-increase resize (alloc)
    vec.resize(2000, 42);
    REQUIRE(vec.size() == 2000);
    REQUIRE(vec.capacity() == 2000);
    REQUIRE(counts.size() > 50);
    counts.reset();

    for (size_t ix = 0; ix < 500; ++ix) {
        REQUIRE(vec[ix] == 0);
    }
    for (size_t ix = 500; ix < 1100; ++ix) {
        REQUIRE(vec[ix] == 123);
    }
    for (size_t ix = 1100; ix < 2000; ++ix) {
        REQUIRE(vec[ix] == 42);
    }

    // size-decrease resize
    vec.resize(800, 99);
    REQUIRE(vec.size() == 800);
    REQUIRE(vec.capacity() == 2000);
    REQUIRE(counts.size() == 0);

    for (size_t ix = 0; ix < 500; ++ix) {
        REQUIRE(vec[ix] == 0);
    }
    for (size_t ix = 500; ix < 800; ++ix) {
        REQUIRE(vec[ix] == 123);
    }
}

TEST_CASE("segmented_vector_resize_obj") {
    auto counts = counts_for_allocator{};
    counter obj_counts;
    INFO(obj_counts);
    {
        auto vec = ankerl::unordered_dense::
            segmented_vector<counter::obj, counting_allocator<counter::obj>, sizeof(counter::obj) * 4>(&counts);

        REQUIRE(vec.size() == 0);
        REQUIRE(vec.capacity() == 0);
        REQUIRE(counts.size() < 2);

        // noop resize
        vec.resize(0);
        REQUIRE(vec.size() == 0);
        REQUIRE(vec.capacity() == 0);
        REQUIRE(counts.size() < 2);

        // size-increase resize
        vec.resize(1100);
        REQUIRE(vec.size() == 1100);
        REQUIRE(vec.capacity() == 1100);
        REQUIRE(counts.size() > 63);
        counts.reset();
        for (size_t ix = 0; ix < 1100; ++ix) {
            REQUIRE(vec[ix] == counter::obj());
        }

        // size-decrease resize
        vec.resize(500);
        REQUIRE(vec.size() == 500);
        REQUIRE(vec.capacity() == 1100);
        REQUIRE(counts.size() == 0);

        for (size_t ix = 0; ix < 500; ++ix) {
            REQUIRE(vec[ix] == counter::obj());
        }

        // noop resize
        vec.resize(500, counter::obj(123, obj_counts));
        REQUIRE(vec.size() == 500);
        REQUIRE(vec.capacity() == 1100);
        REQUIRE(counts.size() == 0);

        for (size_t ix = 0; ix < 500; ++ix) {
            REQUIRE(vec[ix] == counter::obj());
        }

        // size-increase resize (no alloc)
        vec.resize(1100, counter::obj(123, obj_counts));
        REQUIRE(vec.size() == 1100);
        REQUIRE(vec.capacity() == 1100);
        REQUIRE(counts.size() == 0);

        for (size_t ix = 0; ix < 500; ++ix) {
            REQUIRE(vec[ix] == counter::obj());
        }
        for (size_t ix = 500; ix < 1100; ++ix) {
            REQUIRE(vec[ix] == counter::obj(123, obj_counts));
        }

        // size-increase resize (alloc)
        vec.resize(2000, counter::obj(42, obj_counts));
        REQUIRE(vec.size() == 2000);
        REQUIRE(vec.capacity() == 2000);
        REQUIRE(counts.size() > 50);
        counts.reset();

        for (size_t ix = 0; ix < 500; ++ix) {
            REQUIRE(vec[ix] == counter::obj());
        }
        for (size_t ix = 500; ix < 1100; ++ix) {
            REQUIRE(vec[ix] == counter::obj(123, obj_counts));
        }
        for (size_t ix = 1100; ix < 2000; ++ix) {
            REQUIRE(vec[ix] == counter::obj(42, obj_counts));
        }

        // size-decrease resize
        vec.resize(800, counter::obj(99, obj_counts));
        REQUIRE(vec.size() == 800);
        REQUIRE(vec.capacity() == 2000);
        REQUIRE(counts.size() == 0);

        for (size_t ix = 0; ix < 500; ++ix) {
            REQUIRE(vec[ix] == counter::obj());
        }
        for (size_t ix = 500; ix < 800; ++ix) {
            REQUIRE(vec[ix] == counter::obj(123, obj_counts));
        }
    }
    obj_counts.check_all_done();
}

using vec_t = ankerl::unordered_dense::segmented_vector<counter::obj>;
static_assert(sizeof(vec_t) == sizeof(std::vector<counter::obj*>) + sizeof(size_t));

TEST_CASE("bench_segmented_vector" * doctest::test_suite("bench") * doctest::skip()) {
    static constexpr auto num_elements = size_t{21233};

    using namespace std::literals;

    ankerl::nanobench::Rng rng(123);

    auto sv = ankerl::unordered_dense::segmented_vector<size_t>();
    for (size_t i = 0; i < num_elements; ++i) {
        sv.emplace_back(i);
    }

    ankerl::nanobench::Bench().minEpochTime(100ms).batch(sv.size()).run("shuffle stable_vector", [&] {
        rng.shuffle(sv);
    });

    auto c = std::deque<size_t>();
    for (size_t i = 0; i < num_elements; ++i) {
        c.push_back(i);
    }
    ankerl::nanobench::Bench().minEpochTime(100ms).batch(sv.size()).run("shuffle std::deque", [&] {
        rng.shuffle(c);
    });

    auto v = std::vector<size_t>();
    for (size_t i = 0; i < num_elements; ++i) {
        v.push_back(i);
    }
    ankerl::nanobench::Bench().minEpochTime(100ms).batch(sv.size()).run("shuffle std::vector", [&] {
        rng.shuffle(v);
    });
}
// The iterator indexes, so every random access operation is a single step -- but it used to
// advertise forward_iterator_tag, which sent std::distance walking element by element and made
// every algorithm that requires random access ill-formed over it.
TEST_CASE("segmented_vector_iterator_is_random_access") {
    using int_vec_t = ankerl::unordered_dense::segmented_vector<int>;

    static_assert(
        std::is_same_v<std::iterator_traits<int_vec_t::iterator>::iterator_category, std::random_access_iterator_tag>);
    static_assert(
        std::is_same_v<std::iterator_traits<int_vec_t::const_iterator>::iterator_category, std::random_access_iterator_tag>);
    static_assert(
        std::is_same_v<std::iterator_traits<ankerl::unordered_dense::segmented_map<int, int>::iterator>::iterator_category,
                       std::random_access_iterator_tag>);
#if defined(__cpp_lib_concepts)
    static_assert(std::random_access_iterator<int_vec_t::iterator>);
    static_assert(std::random_access_iterator<int_vec_t::const_iterator>);
#endif

    auto vec = int_vec_t();
    for (int i = 0; i < 1000; ++i) {
        vec.emplace_back(999 - i);
    }

    // this is the operator-() answer, not a walk
    REQUIRE(std::distance(vec.begin(), vec.end()) == 1000);
    REQUIRE(std::distance(vec.begin() + 400, vec.end() - 100) == 500);

    // it[n] and n + it
    REQUIRE(vec.begin()[7] == 992);
    REQUIRE(*(3 + vec.begin()) == 996);
    REQUIRE(*(vec.begin() + 3) == 996);

    // and an algorithm that only compiles for a random access iterator
    std::sort(vec.begin(), vec.end());
    for (int i = 0; i < 1000; ++i) {
        REQUIRE(vec[static_cast<size_t>(i)] == i);
    }
    REQUIRE(std::binary_search(vec.begin(), vec.end(), 727));
}

// Four elements to a block, so every step in these tests crosses a block boundary -- which is
// where an index-based iterator is least like a pointer.
using small_block_vec_t = ankerl::unordered_dense::segmented_vector<int, std::allocator<int>, sizeof(int) * 4>;

// The rest of the random access iterator interface. The map only ever uses ++, *, - and the
// comparisons against end(), so everything else here is reached by user code and by algorithms and
// by nothing in these tests -- post-increment could have called operator--, -= could have added,
// and all four relational operators could have been each other.
//
// The block size is four elements, so every one of these steps crosses a block boundary, which is
// where an index-based iterator is least like a pointer.
TEST_CASE("segmented_vector_iterator_operations") {
    auto vec = small_block_vec_t();
    for (int i = 0; i < 20; ++i) {
        vec.emplace_back(i);
    }

    auto const first = vec.begin();
    auto const fifth = vec.begin() + 5;

    // Strict, so `<` becoming `<=` is a different answer for the equal case, and becoming `>` is a
    // different answer for the unequal one.
    REQUIRE(first < fifth);
    REQUIRE(!(fifth < first));
    REQUIRE(!(first < first));

    REQUIRE(fifth > first);
    REQUIRE(!(first > fifth));
    REQUIRE(!(first > first));

    REQUIRE(first <= fifth);
    REQUIRE(first <= first);
    REQUIRE(!(fifth <= first));

    REQUIRE(fifth >= first);
    REQUIRE(first >= first);
    REQUIRE(!(first >= fifth));

    // Post-increment returns the old position and moves forward; post-decrement the other way.
    auto it = vec.begin() + 3;
    auto const before_inc = it++;
    REQUIRE(before_inc == vec.begin() + 3);
    REQUIRE(it == vec.begin() + 4);
    REQUIRE(*before_inc == 3);
    REQUIRE(*it == 4);

    auto const before_dec = it--;
    REQUIRE(before_dec == vec.begin() + 4);
    REQUIRE(it == vec.begin() + 3);
    REQUIRE(*it == 3);

    // += and -= move by the amount given, in the direction the name says.
    auto moving = vec.begin();
    moving += 11;
    REQUIRE(*moving == 11);
    moving -= 7;
    REQUIRE(*moving == 4);
    REQUIRE(moving == vec.begin() + 4);
    REQUIRE(moving - vec.begin() == 4);

    // const_iterator compares against iterator, which is the pair the map's own end() checks use.
    auto const cit = vec.cbegin() + 4;
    REQUIRE(cit == moving);
    REQUIRE(cit <= moving);
    REQUIRE(cit >= moving);
    REQUIRE(vec.cbegin() < cit);
}

TEST_CASE("segmented_vector_back_is_the_last_element") {
    auto vec = small_block_vec_t();

    // Every size from one element to several blocks, so back() is asked both in the middle of a
    // block and at its very first slot -- the two cases an off-by-one index lands differently in.
    for (int i = 0; i < 20; ++i) {
        vec.emplace_back(i * 1000 + 7);
        REQUIRE(vec.back() == i * 1000 + 7);
        REQUIRE(vec.back() == vec[vec.size() - 1]);
        REQUIRE(std::as_const(vec).back() == i * 1000 + 7);
    }

    while (!vec.empty()) {
        auto const expected = static_cast<int>(vec.size() - 1) * 1000 + 7;
        REQUIRE(vec.back() == expected);
        vec.pop_back();
    }
}

// resize() growing a vector that is not empty. Every existing case grows from zero, where "how many
// more do we need" is the same number whichever way it is worked out.
TEST_CASE("segmented_vector_resize_grows_a_non_empty_vector") {
    auto vec = small_block_vec_t();
    vec.resize(5, 1);
    REQUIRE(vec.size() == 5);

    vec.resize(23, 2);
    REQUIRE(vec.size() == 23);
    for (size_t i = 0; i < 5; ++i) {
        REQUIRE(vec[i] == 1);
    }
    for (size_t i = 5; i < 23; ++i) {
        REQUIRE(vec[i] == 2);
    }

    // ... and the value-initializing overload, from a non-empty vector as well.
    vec.resize(30);
    REQUIRE(vec.size() == 30);
    for (size_t i = 23; i < 30; ++i) {
        REQUIRE(vec[i] == 0);
    }
    REQUIRE(vec[22] == 2);
}

// shrink_to_fit has to actually hand blocks back -- a loop that never runs leaves the memory held,
// and one that runs once too often frees a block that still has elements in it. The allocator is
// what can see the first; the sanitizer legs see the second.
TEST_CASE("segmented_vector_shrink_to_fit_frees_exactly_the_empty_blocks") {
    auto counts = counts_for_allocator{};
    auto vec = ankerl::unordered_dense::segmented_vector<int, counting_allocator<int>, sizeof(int) * 4>(&counts);

    for (int i = 0; i < 100; ++i) {
        vec.emplace_back(i);
    }
    REQUIRE(counts.size() > 20);
    REQUIRE(vec.capacity() == 100);

    vec.resize(9);
    REQUIRE(vec.capacity() == 100); // shrinking the size does not hand anything back
    vec.shrink_to_fit();

    // 9 elements at 4 per block is 3 blocks, so exactly 12 slots -- capacity() is m_blocks.size()
    // times the block size, which makes it a direct count of the blocks still held. Asking the
    // allocator instead would not do: m_blocks is itself allocated through it, and its own
    // shrink_to_fit records an event whether or not a single block was freed.
    REQUIRE(vec.capacity() == 12);
    REQUIRE(vec.size() == 9);
    for (int i = 0; i < 9; ++i) {
        REQUIRE(vec[static_cast<size_t>(i)] == i);
    }
    REQUIRE(vec.back() == 8);

    // Shrinking again has nothing left to give back.
    counts.reset();
    vec.shrink_to_fit();
    REQUIRE(counts.size() == 0);
    REQUIRE(vec.capacity() == 12);
}

// The free swap beside the member one is what an unqualified `swap(a, b)` finds by ADL, which is
// how generic code swaps two of these. Nothing was calling it: its body could be deleted, leaving a
// swap that silently did nothing, with the whole suite still green. The member swap is exercised
// through the table, so only this one-line forwarder was uncovered.
TEST_CASE("segmented_vector_free_swap_forwards_to_the_member") {
    auto a = ankerl::unordered_dense::segmented_vector<int>();
    auto b = ankerl::unordered_dense::segmented_vector<int>();
    for (int i = 0; i < 100; ++i) {
        a.emplace_back(i);
    }
    b.emplace_back(-1);

    using std::swap;
    swap(a, b);

    REQUIRE(a.size() == 1);
    REQUIRE(a[0] == -1);
    REQUIRE(b.size() == 100);
    for (int i = 0; i < 100; ++i) {
        REQUIRE(b[static_cast<size_t>(i)] == i);
    }
}

// The segment size the alias takes, against the things it must not disturb: the default is a map
// with a default segmented_vector in the container slot (#399), and a caller who brought their own
// container keeps it. Passing both a container and a size is a static_assert, which is why only the
// legal spelling appears here.
TEST_CASE("segmented_map_segment_size_reaches_the_container_and_defaults_unchanged") {
    namespace udm = ankerl::unordered_dense;
    using pair_t = std::pair<int, int>;

    static_assert(std::is_same_v<udm::segmented_map<int, int>,
                                 udm::detail::table<int,
                                                    int,
                                                    udm::hash<int>,
                                                    std::equal_to<int>,
                                                    udm::segmented_vector<pair_t, std::allocator<pair_t>>,
                                                    udm::bucket_type::group>>);
    static_assert(
        std::is_same_v<
            udm::segmented_set<int>,
            udm::detail::
                table<int, void, udm::hash<int>, std::equal_to<int>, udm::segmented_vector<int>, udm::bucket_type::group>>);

    // The size reaches the container, for every alias that takes one -- each is a hand-written
    // parameter list that could have dropped or misordered it.
    constexpr auto mb = std::size_t{1} << 20U;
    static_assert(std::is_same_v<udm::segmented_map<int,
                                                    int,
                                                    udm::hash<int>,
                                                    std::equal_to<int>,
                                                    std::allocator<pair_t>,
                                                    udm::bucket_type::group,
                                                    mb>::value_container_type,
                                 udm::segmented_vector<pair_t, std::allocator<pair_t>, mb>>);
    static_assert(
        std::is_same_v<
            udm::segmented_set<int, udm::hash<int>, std::equal_to<int>, std::allocator<int>, udm::bucket_type::group, mb>::
                value_container_type,
            udm::segmented_vector<int, std::allocator<int>, mb>>);
#if defined(ANKERL_UNORDERED_DENSE_PMR)
    static_assert(
        std::is_same_v<udm::pmr::segmented_map<int, int, udm::hash<int>, std::equal_to<int>, udm::bucket_type::group, mb>::
                           value_container_type,
                       udm::segmented_vector<pair_t, ANKERL_UNORDERED_DENSE_PMR::polymorphic_allocator<pair_t>, mb>>);
    static_assert(
        std::is_same_v<udm::pmr::segmented_set<int, udm::hash<int>, std::equal_to<int>, udm::bucket_type::group, mb>::
                           value_container_type,
                       udm::segmented_vector<int, ANKERL_UNORDERED_DENSE_PMR::polymorphic_allocator<int>, mb>>);
#endif

    // A container in the allocator slot is passed through, which is the only spelling that compiles
    // once a container is there.
    using own = udm::segmented_vector<pair_t, std::allocator<pair_t>, 8192>;
    static_assert(
        std::is_same_v<udm::segmented_map<int, int, udm::hash<int>, std::equal_to<int>, own>::value_container_type, own>);

    auto map = udm::
        segmented_map<int, int, udm::hash<int>, std::equal_to<int>, std::allocator<pair_t>, udm::bucket_type::group, mb>();
    for (int i = 0; i < 10000; ++i) {
        map[i] = i;
    }
    REQUIRE(map.size() == 10000);
    REQUIRE(map.find(9999)->second == 9999);
}

namespace {

// Writes its id into a log when it is destroyed. Built in place and never moved in these tests; a
// default-constructed one, which resize() would make, logs nothing.
struct logs_destruction {
    std::vector<int>* log = nullptr;
    int id = -1;

    logs_destruction() = default;

    logs_destruction(std::vector<int>* l, int i)
        : log(l)
        , id(i) {}
    logs_destruction(logs_destruction const&) = delete;
    logs_destruction(logs_destruction&&) = delete;
    auto operator=(logs_destruction const&) -> logs_destruction& = delete;
    auto operator=(logs_destruction&&) -> logs_destruction& = delete;
    ~logs_destruction() {
        if (log != nullptr) {
            log->push_back(id);
        }
    }
};

// Records the address of every block of int it hands back, in order. The block index, a vector of
// pointers, goes through a rebound copy and is not recorded.
template <typename T>
struct logs_deallocation {
    using value_type = T;
    std::vector<void const*>* freed;

    explicit logs_deallocation(std::vector<void const*>* f)
        : freed(f) {}
    template <typename U>
    logs_deallocation(logs_deallocation<U> const& other) // NOLINT(google-explicit-constructor,hicpp-explicit-conversions)
        : freed(other.freed) {}

    auto allocate(std::size_t n) -> T* {
        return std::allocator<T>{}.allocate(n);
    }
    void deallocate(T* p, std::size_t n) {
        if constexpr (std::is_same_v<T, int>) {
            freed->push_back(p);
        }
        std::allocator<T>{}.deallocate(p, n);
    }
    template <typename U>
    auto operator==(logs_deallocation<U> const& other) const -> bool {
        return freed == other.freed;
    }
    template <typename U>
    auto operator!=(logs_deallocation<U> const& other) const -> bool {
        return !(*this == other);
    }
};

// n-1, n-2, ..., 0
auto descending(int n) -> std::vector<int> {
    auto v = std::vector<int>(static_cast<std::size_t>(n));
    std::iota(v.rbegin(), v.rend(), 0);
    return v;
}

// four elements to a block, so fifty cross thirteen blocks
using logging_vector = ankerl::unordered_dense::
    segmented_vector<logs_destruction, std::allocator<logs_destruction>, sizeof(logs_destruction) * 4>;

void fill(logging_vector& vec, std::vector<int>& log, int n) {
    for (int i = 0; i < n; ++i) {
        vec.emplace_back(&log, i);
    }
}

} // namespace

// Everything goes in the reverse of the order it was made, the element destroyed last first and the
// block freed last first: notes/index-design.md, "Tearing a segmented_map down in reverse".
TEST_CASE("segmented_vector_destroys_last_element_first") {
    constexpr int n = 50;
    auto log = std::vector<int>();
    {
        auto vec = logging_vector();
        fill(vec, log, n);
    }
    REQUIRE(log == descending(n));

    log.clear();
    auto vec = logging_vector();
    fill(vec, log, n);
    vec.clear();
    REQUIRE(log == descending(n));

    // resize() to a smaller size takes the tail off the same way
    log.clear();
    fill(vec, log, n);
    vec.resize(n / 2);
    auto tail = descending(n);
    tail.resize(n / 2);
    REQUIRE(log == tail);
    REQUIRE(vec.size() == n / 2);
    log.clear();
}

TEST_CASE("segmented_vector_frees_last_block_first") {
    auto freed = std::vector<void const*>();
    auto expected = std::vector<void const*>();
    {
        using alloc = logs_deallocation<int>;
        auto vec = ankerl::unordered_dense::segmented_vector<int, alloc, sizeof(int) * 4>(alloc(&freed));
        for (int i = 0; i < 50; ++i) {
            vec.emplace_back(i);
        }
        for (std::size_t i = 0; i < vec.size(); i += 4) {
            expected.push_back(&vec[i]); // the start of each block
        }
    }
    REQUIRE(expected.size() == 13);
    REQUIRE(freed == std::vector<void const*>(expected.rbegin(), expected.rend()));
}

TEST_CASE("segmented_map_destroys_the_last_inserted_value_first") {
    constexpr int n = 1000;
    auto log = std::vector<int>();
    {
        auto map = ankerl::unordered_dense::segmented_map<int, logs_destruction>();
        for (int i = 0; i < n; ++i) {
            map.try_emplace(i, &log, i);
        }
    }
    REQUIRE(log == descending(n));

    log.clear();
    auto map = ankerl::unordered_dense::segmented_map<int, logs_destruction>();
    for (int i = 0; i < n; ++i) {
        map.try_emplace(i, &log, i);
    }
    map.clear();
    REQUIRE(log == descending(n));
}

namespace {

// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables)
int g_made_by_allocator = 0;

// Counts what a container makes and destroys through it.
template <typename T>
struct constructing_allocator {
    using value_type = T;

    constructing_allocator() = default;
    template <typename U>
    // NOLINTNEXTLINE(google-explicit-constructor,hicpp-explicit-conversions)
    constructing_allocator(constructing_allocator<U> const& /*other*/) noexcept {}

    auto allocate(std::size_t n) -> T* {
        return std::allocator<T>{}.allocate(n);
    }
    void deallocate(T* p, std::size_t n) {
        std::allocator<T>{}.deallocate(p, n);
    }
    template <typename... Args>
    void construct(T* p, Args&&... args) {
        ::new (static_cast<void*>(p)) T(std::forward<Args>(args)...);
        if constexpr (std::is_same_v<T, int>) { // and not the pointers to the segments
            ++g_made_by_allocator;
        }
    }
    void destroy(T* p) {
        p->~T();
        if constexpr (std::is_same_v<T, int>) { // and not the pointers to the segments
            --g_made_by_allocator;
        }
    }
    friend auto operator==(constructing_allocator const& /*a*/, constructing_allocator const& /*b*/) noexcept -> bool {
        return true;
    }
    friend auto operator!=(constructing_allocator const& /*a*/, constructing_allocator const& /*b*/) noexcept -> bool {
        return false;
    }
};

} // namespace

TEST_CASE("segmented_vector_makes_and_destroys_through_its_allocator") {
    using alloc = constructing_allocator<int>;
    {
        auto vec = ankerl::unordered_dense::segmented_vector<int, alloc, sizeof(int) * 16>();
        for (int i = 0; i < 100; ++i) {
            vec.emplace_back(i);
        }
        REQUIRE(g_made_by_allocator == 100);
        vec.pop_back();
        REQUIRE(g_made_by_allocator == 99);
        auto copy = vec;
        REQUIRE(g_made_by_allocator == 198);
        copy.resize(10);
        REQUIRE(g_made_by_allocator == 109);
        copy.resize(20);
        REQUIRE(g_made_by_allocator == 119);
        REQUIRE(copy[9] == 9);
        REQUIRE(copy[19] == 0);
        copy.clear();
        REQUIRE(g_made_by_allocator == 99);
    }
    REQUIRE(g_made_by_allocator == 0);
}

#if defined(ANKERL_UNORDERED_DENSE_PMR) && defined(__linux__)

// An element that takes a memory resource gets the map's, as in std::pmr::vector. It got the default one.
TEST_CASE("pmr_segmented_map_hands_its_resource_on") {
    namespace pmr = ANKERL_UNORDERED_DENSE_PMR;
    using map_type = ankerl::unordered_dense::pmr::segmented_map<pmr::string, pmr::vector<int>>;
    auto pool = pmr::monotonic_buffer_resource();
    auto map = map_type(0, &pool);
    map.try_emplace("a key", 3U, 7);
    map["another key"].push_back(1);
    map.emplace("a third", pmr::vector<int>{1, 2});
    REQUIRE(map.size() == 3);
    auto const copy = map_type(map, &pool);
    for (auto const* m : {&std::as_const(map), &copy}) {
        for (auto const& entry : *m) {
            REQUIRE(entry.first.get_allocator().resource() == &pool);
            REQUIRE(entry.second.get_allocator().resource() == &pool);
        }
    }
    REQUIRE(copy == map);
}

#endif

// The number of blocks wrapped around to zero, and reserve() then allocated until no memory was left.
TEST_CASE("segmented_vector_reserve_near_size_max_throws") {
    auto vec = ankerl::unordered_dense::segmented_vector<std::uint64_t>();
    vec.emplace_back(1U);
    auto const capacity = vec.capacity();
    auto const max = (std::numeric_limits<std::size_t>::max)();
    for (std::size_t less = 0; less < 3; ++less) {
        REQUIRE_THROWS_AS(vec.reserve(max - less), std::length_error);
        REQUIRE_THROWS_AS(vec.resize(max - less), std::length_error);
    }
    REQUIRE(vec.capacity() == capacity);
    REQUIRE(vec.size() == 1);
    REQUIRE(vec[0] == 1U);
}

namespace {

// Refuses what is large only: in a debug build MSVC's std::vector allocates a proxy in its noexcept constructor.
template <typename T>
struct no_memory_allocator {
    using value_type = T;

    no_memory_allocator() = default;
    template <typename U>
    explicit no_memory_allocator(no_memory_allocator<U> const& /*other*/) noexcept {}

    [[nodiscard]] auto allocate(std::size_t n) -> T* {
        if (n > 1000) {
            throw std::bad_alloc();
        }
        return std::allocator<T>().allocate(n);
    }
    void deallocate(T* p, std::size_t n) noexcept {
        std::allocator<T>().deallocate(p, n);
    }

    friend auto operator==(no_memory_allocator const& /*a*/, no_memory_allocator const& /*b*/) noexcept -> bool {
        return true;
    }
    friend auto operator!=(no_memory_allocator const& /*a*/, no_memory_allocator const& /*b*/) noexcept -> bool {
        return false;
    }
};

} // namespace

// The elements are not in one array, so more than half of the address space is not too much to ask for: a 32 bit
// process can have it.
TEST_CASE("segmented_vector_reserve_leaves_it_to_the_allocator_what_there_is") {
    auto const max = (std::numeric_limits<std::size_t>::max)();
    auto vec = ankerl::unordered_dense::segmented_vector<std::uint64_t, no_memory_allocator<std::uint64_t>>();
    REQUIRE_THROWS_AS(vec.reserve(max / sizeof(std::uint64_t) / 10 * 6), std::bad_alloc);
    auto bytes = ankerl::unordered_dense::segmented_vector<unsigned char, no_memory_allocator<unsigned char>>();
    REQUIRE_THROWS_AS(bytes.reserve(max / 10 * 6), std::bad_alloc);
    REQUIRE_THROWS_AS(bytes.reserve(max - 1), std::length_error);
}

namespace {

// clang and MSVC rejected this one for the segmented containers, while std::vector and map took it
struct segmented_node {
    ankerl::unordered_dense::segmented_map<int, segmented_node> m_children{};
    ankerl::unordered_dense::segmented_vector<segmented_node> m_more{};
    int m_value = 0;
};

} // namespace

TEST_CASE("segmented_map_of_an_incomplete_type") {
    auto node = segmented_node();
    for (int i = 0; i < 100; ++i) {
        node.m_children[i].m_children[i].m_value = i;
        node.m_more.emplace_back().m_value = i;
    }
    auto const copy = node;
    for (int i = 0; i < 100; ++i) {
        REQUIRE(copy.m_children.at(i).m_children.at(i).m_value == i);
        REQUIRE(copy.m_more[static_cast<std::size_t>(i)].m_value == i);
    }
}
