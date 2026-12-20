#include <ankerl/unordered_dense.h>

#include <app/doctest.h>

#include <fmt/format.h>

#include <cstddef>     // for size_t
#include <cstdint>     // for uint64_t
#include <stdexcept>   // thrown in no_null_memory_resource
#include <string>      // for string, to_string
#include <string_view> // for string_view
#include <utility>     // for move
#include <vector>      // for vector

#if defined(ANKERL_UNORDERED_DENSE_PMR)

// windows' vector has different allocation behavior, macos has linker errors
#    if __linux__

class logging_memory_resource : public ANKERL_UNORDERED_DENSE_PMR::memory_resource {
    auto do_allocate(std::size_t bytes, std::size_t alignment) -> void* override {
        fmt::print("+ {} bytes, {} alignment\n", bytes, alignment);
        return ANKERL_UNORDERED_DENSE_PMR::new_delete_resource()->allocate(bytes, alignment);
    }

    void do_deallocate(void* p, std::size_t bytes, std::size_t alignment) override {
        fmt::print("- {} bytes, {} alignment, {} ptr\n", bytes, alignment, p);
        return ANKERL_UNORDERED_DENSE_PMR::new_delete_resource()->deallocate(p, bytes, alignment);
    }

    [[nodiscard]] auto do_is_equal(const ANKERL_UNORDERED_DENSE_PMR::memory_resource& other) const noexcept -> bool override {
        return this == &other;
    }
};

class no_null_memory_resource : public ANKERL_UNORDERED_DENSE_PMR::memory_resource {
    auto do_allocate(std::size_t bytes, std::size_t alignment) -> void* override {
        if (bytes == 0) {
            throw std::runtime_error("no_null_memory_resource::do_allocate should not do_allocate 0");
        }
        return ANKERL_UNORDERED_DENSE_PMR::new_delete_resource()->allocate(bytes, alignment);
    }

    void do_deallocate(void* p, std::size_t bytes, std::size_t alignment) override {
        if (nullptr == p || 0U == bytes || 0U == alignment) {
            throw std::runtime_error("no_null_memory_resource::do_deallocate should not deallocate with any 0 value");
        }
        return ANKERL_UNORDERED_DENSE_PMR::new_delete_resource()->deallocate(p, bytes, alignment);
    }

    [[nodiscard]] auto do_is_equal(const ANKERL_UNORDERED_DENSE_PMR::memory_resource& other) const noexcept -> bool override {
        return this == &other;
    }
};

class track_peak_memory_resource : public ANKERL_UNORDERED_DENSE_PMR::memory_resource {
    uint64_t m_peak = 0;
    uint64_t m_current = 0;
    uint64_t m_num_allocs = 0;
    uint64_t m_num_deallocs = 0;
    mutable uint64_t m_num_is_equals = 0;

    auto do_allocate(std::size_t bytes, std::size_t alignment) -> void* override {
        ++m_num_allocs;
        m_current += bytes;
        if (m_current > m_peak) {
            m_peak = m_current;
        }
        return ANKERL_UNORDERED_DENSE_PMR::new_delete_resource()->allocate(bytes, alignment);
    }

    void do_deallocate(void* p, std::size_t bytes, std::size_t alignment) override {
        if (p == nullptr) {
            return;
        }
        ++m_num_deallocs;
        m_current -= bytes;
        return ANKERL_UNORDERED_DENSE_PMR::new_delete_resource()->deallocate(p, bytes, alignment);
    }

    [[nodiscard]] auto do_is_equal(const ANKERL_UNORDERED_DENSE_PMR::memory_resource& other) const noexcept -> bool override {
        ++m_num_is_equals;
        return this == &other;
    }

public:
    [[nodiscard]] auto current() const -> uint64_t {
        return m_current;
    }

    [[nodiscard]] auto peak() const -> uint64_t {
        return m_peak;
    }

    [[nodiscard]] auto num_allocs() const -> uint64_t {
        return m_num_allocs;
    }

    [[nodiscard]] auto num_deallocs() const -> uint64_t {
        return m_num_deallocs;
    }

    [[nodiscard]] auto num_is_equals() const -> uint64_t {
        return m_num_is_equals;
    }
};

TYPE_TO_STRING_PMR_MAP(uint64_t, uint64_t);

TEST_CASE_PMR_MAP("pmr", uint64_t, uint64_t) {
    auto mr = track_peak_memory_resource();
    {
        REQUIRE(mr.current() == 0);
        auto map = map_t(&mr);

        for (size_t i = 0; i < 1; ++i) {
            map[i] = i;
        }
        REQUIRE(mr.current() != 0);

        // gets a copy, but it has the same memory resource
        auto alloc = map.get_allocator();
        REQUIRE(alloc.resource() == &mr);
    }
    REQUIRE(mr.current() == 0);
}

TEST_CASE_PMR_MAP("pmr_no_null", uint64_t, uint64_t) {
    auto mr = no_null_memory_resource();
    {
        auto map = map_t(&mr);
    }
    {
        auto map = map_t(&mr);
        for (size_t i = 0; i < 1; ++i) {
            map[i] = i;
        }
    }

    {
        auto map = map_t(&mr);
        for (size_t i = 0; i < 1; ++i) {
            map[i] = i;
        }
        auto map2 = std::move(map);
    }
}

void show([[maybe_unused]] track_peak_memory_resource const& mr, [[maybe_unused]] std::string_view name) {
    // fmt::print("{}: {} allocs, {} deallocs, {} is_equals\n", name, mr.num_allocs(), mr.num_deallocs(), mr.num_is_equals());
}

// the following tests are vector specific, so don't use segmented_vector
//
// The counts below are derived rather than written down, because they encode how many arrays the
// index is made of and that is a layout decision the header is free to change: it was one array of
// buckets, then two (the groups and the value indices beside them), and is now one again with each
// group's indices inside its own block. Every count here is some number of "build a populated
// table" and "build an index", so they are spelled that way and a layout change moves them by
// itself. That is the whole reason `array_count` exists.
using index_t = ankerl::unordered_dense::detail::group_storage<ankerl::unordered_dense::bucket_type::group,
                                                               std::allocator<std::pair<uint64_t, uint64_t>>>;
// the values, plus however many arrays the index is
constexpr auto populated_table = 1 + int{index_t::array_count};
constexpr auto index_only = int{index_t::array_count};

TEST_CASE("pmr_copy") {
    using map_t = ankerl::unordered_dense::pmr::map<uint64_t, uint64_t>;
    auto mr1 = track_peak_memory_resource();
    auto map1 = map_t(&mr1);
    map1[1] = 2;

    auto mr2 = track_peak_memory_resource();
    auto map2 = map_t(&mr2);
    map2[3] = 4;
    show(mr1, "mr1");
    show(mr2, "mr2");

    map1 = map2;
    REQUIRE(map1.size() == 1);
    REQUIRE(map1.find(3) != map1.end());
    show(mr1, "mr1");
    show(mr2, "mr2");

    REQUIRE(mr1.num_allocs() == populated_table + index_only);
    REQUIRE(mr1.num_deallocs() == index_only); // the index it threw away
    REQUIRE(mr1.num_is_equals() == 0);

    REQUIRE(mr2.num_allocs() == populated_table);
    REQUIRE(mr2.num_deallocs() == 0);
    REQUIRE(mr2.num_is_equals() == 0);
}

TEST_CASE("pmr_move_different_mr") {
    using map_t = ankerl::unordered_dense::pmr::map<uint64_t, uint64_t>;

    auto mr1 = track_peak_memory_resource();
    auto map1 = map_t(&mr1);
    map1[1] = 2;

    auto mr2 = track_peak_memory_resource();
    auto map2 = map_t(&mr2);
    map2[3] = 4;
    show(mr1, "mr1");
    show(mr2, "mr2");

    map1 = std::move(map2);
    REQUIRE(map1.size() == 1);
    REQUIRE(map1.find(3) != map1.end());
    show(mr1, "mr1");
    show(mr2, "mr2");

    REQUIRE(mr1.num_allocs() == populated_table + index_only);
    REQUIRE(mr1.num_deallocs() == index_only); // the index it threw away

    REQUIRE(mr2.num_allocs() == populated_table);
    REQUIRE(mr2.num_deallocs() == 0);

    // The total, not one comparison per resource -- that split is only how libstdc++ and Apple's
    // libc++ happen to land. Two comparisons are made in all three standard libraries this is
    // built against: table's own "same allocator?" check, and one inside std::vector's move
    // assignment. pmr counts each against its left operand, and that is the half nothing pins
    // down: table always asks mr1, while vector asks the source (mr2) under libstdc++ and the
    // target (mr1) under libc++ 18. Same two comparisons, split 1/1 on one and 2/0 on the other.
    //
    // Kept as an equality rather than relaxed to "at least one", because the count is what would
    // notice a redundant allocator comparison being added to the move path, and because all three
    // libraries do agree on it. A fourth that does not will say so here, which is the useful
    // outcome -- it is how the 2/0 split was found in the first place.
    REQUIRE(mr1.num_is_equals() + mr2.num_is_equals() == 2);
}

TEST_CASE("pmr_move_same_mr") {
    using map_t = ankerl::unordered_dense::pmr::map<uint64_t, uint64_t>;

    auto mr1 = track_peak_memory_resource();
    auto map1 = map_t(&mr1);
    map1[1] = 2;
    REQUIRE(mr1.num_allocs() == populated_table);
    REQUIRE(mr1.num_deallocs() == 0);
    REQUIRE(mr1.num_is_equals() == 0);

    auto map2 = ankerl::unordered_dense::pmr::map<uint64_t, uint64_t>(&mr1);
    map2[3] = 4;
    show(mr1, "mr1");

    map1 = std::move(map2);
    REQUIRE(map1.size() == 1);
    REQUIRE(map1.find(3) != map1.end());
    show(mr1, "mr1");

    // One populated table's worth per map -- the values and the arrays of the index -- and nothing
    // for the move: map1's index and values are handed over rather than copied, and map2 is left as
    // a default constructed map, which no longer means "with a freshly allocated index". That last
    // one is what used to make this one higher still.
    REQUIRE(mr1.num_allocs() == 2 * populated_table);
    REQUIRE(mr1.num_deallocs() == populated_table);
    REQUIRE(mr1.num_is_equals() == 0);
}

TEST_CASE("pmr_erase_string") {
    // Erasing the middle of a pmr map moves the back value into the hole. The value container here is a pmr vector,
    // so that move goes through move-assign, not a placement new: this checks the erase path with string keys and
    // a polymorphic allocator, which the in-place move is not used for.
    using map_t = ankerl::unordered_dense::pmr::map<std::pmr::string, uint64_t>;
    auto mr = track_peak_memory_resource();
    auto map = map_t(&mr);
    for (uint64_t i = 0; i < 1000; ++i) {
        map.emplace(std::pmr::string("a long key that does not fit in the small buffer " + std::to_string(i)), i);
    }
    for (uint64_t i = 0; i < 1000; i += 3) {
        auto const key = std::pmr::string("a long key that does not fit in the small buffer " + std::to_string(i));
        REQUIRE(map.erase(key) == 1);
    }
    REQUIRE(map.size() == 666);
    for (uint64_t i = 0; i < 1000; ++i) {
        auto const key = std::pmr::string("a long key that does not fit in the small buffer " + std::to_string(i));
        auto const it = map.find(key);
        if (i % 3 == 0) {
            REQUIRE(it == map.end());
        } else {
            REQUIRE(it != map.end());
            REQUIRE(it->second == i);
        }
    }
}

#    endif
#endif