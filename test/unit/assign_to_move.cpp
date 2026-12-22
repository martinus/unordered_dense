#include <ankerl/unordered_dense.h>

#define ENABLE_LOG_LINE
#include <app/print.h>

#include <app/doctest.h>

#include <cstddef>
#include <cstdint>
#include <type_traits> // for remove_reference, remove_referen...
#include <utility>     // for move
#include <vector>      // for vector

TEST_CASE_MAP("assign_to_moved", int, int) {
    auto a = map_t();
    a[1] = 2;
    auto moved = std::move(a);
    REQUIRE(moved.size() == 1U);

    auto c = map_t();
    c[3] = 4;

    // assign to a moved map
    a = c;
}

TEST_CASE_MAP("move_to_moved", int, int) {
    auto a = map_t();
    a[1] = 2;
    auto moved = std::move(a);

    auto c = map_t();
    c[3] = 4;

    // assign to a moved map
    a = std::move(c);

    a[5] = 6;
    moved[6] = 7;
    REQUIRE(moved[6] == 7);
}

TEST_CASE_MAP("swap", int, int) {
    {
        auto b = map_t();
        {
            auto a = map_t();
            b[1] = 2;

            a.swap(b);
            REQUIRE(a.end() != a.find(1));
            REQUIRE(b.end() == b.find(1));
        }
        REQUIRE(b.end() == b.find(1));
        b[2] = 3;
        REQUIRE(b.end() != b.find(2));
        REQUIRE(b.size() == 1);
    }

    {
        auto a = map_t();
        {
            auto b = map_t();
            b[1] = 2;

            a.swap(b);
            REQUIRE(a.end() != a.find(1));
            REQUIRE(b.end() == b.find(1));
        }
        REQUIRE(a.end() != a.find(1));
        a[2] = 3;
        REQUIRE(a.end() != a.find(2));
        REQUIRE(a.size() == 2);
    }

    {
        auto a = map_t();
        {
            auto b = map_t();
            a.swap(b);
            REQUIRE(a.end() == a.find(1));
            REQUIRE(b.end() == b.find(1));
        }
        REQUIRE(a.end() == a.find(1));
    }
}

namespace {

// Has no default constructor.
struct seeded_hash {
    std::uint64_t m_seed;

    explicit seeded_hash(std::uint64_t seed)
        : m_seed(seed) {}
    auto operator()(int i) const noexcept -> std::uint64_t {
        return ankerl::unordered_dense::hash<std::uint64_t>{}(m_seed ^ static_cast<std::uint64_t>(i));
    }
};

auto hash_function(int const& i) -> std::size_t {
    return static_cast<std::size_t>(i);
}

} // namespace

// Move assignment gave the source a default constructed hash: it did not compile without a default
// constructor, and a function pointer came out null, so the next insert called it.
TEST_CASE("move_assignment_does_not_default_construct_the_hash") {
    SUBCASE("a hash without a default constructor") {
        using map_t = ankerl::unordered_dense::map<int, int, seeded_hash>;
        auto a = map_t(0, seeded_hash(1));
        auto b = map_t(0, seeded_hash(2));
        a[1] = 2;
        b = std::move(a);
        REQUIRE(b.at(1) == 2);
        REQUIRE(b.hash_function().m_seed == 1);
        a[3] = 4; // NOLINT(bugprone-use-after-move,hicpp-invalid-access-moved)
        REQUIRE(a.size() == 1);
        REQUIRE(a.at(3) == 4);
    }
    SUBCASE("a function pointer") {
        using map_t = ankerl::unordered_dense::map<int, int, std::size_t (*)(int const&)>;
        auto a = map_t(0, &hash_function);
        auto b = map_t(0, &hash_function);
        a[1] = 2;
        b = std::move(a);
        REQUIRE(b.at(1) == 2);
        a[3] = 4; // NOLINT(bugprone-use-after-move,hicpp-invalid-access-moved)
        REQUIRE(a.size() == 1);
        REQUIRE(a.at(3) == 4);
    }
}
