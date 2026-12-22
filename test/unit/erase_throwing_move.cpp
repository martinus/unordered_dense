#include <ankerl/unordered_dense.h>

#include <app/doctest.h>

#include <cstdint>
#include <stdexcept>
#include <string>

namespace {

// A value whose move constructor throws when armed. extract() hands the erased value to a callback that moves it into
// the caller's storage, and that happens after the bucket has already been shifted down: if the move throws there and
// nothing puts the table back together, m_values keeps an element that no bucket points at, so size() counts an
// element that cannot be found.
struct bomb {
    int m_value = 0;
    static inline bool s_armed = false; // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)

    bomb() = default;

    explicit bomb(int value)
        : m_value(value) {}

    bomb(bomb const& other) = default;

    // NOLINTNEXTLINE(performance-noexcept-move-constructor)
    bomb(bomb&& other) noexcept(false)
        : m_value(other.m_value) {
        if (s_armed) {
            throw std::runtime_error("boom");
        }
    }

    auto operator=(bomb const& other) -> bomb& = default;

    // NOLINTNEXTLINE(performance-noexcept-move-constructor)
    auto operator=(bomb&& other) noexcept(false) -> bomb& {
        m_value = other.m_value;
        return *this;
    }

    ~bomb() = default;

    auto operator==(bomb const& other) const -> bool {
        return m_value == other.m_value;
    }
};

struct bomb_hash {
    using is_avalanching = void;
    auto operator()(bomb const& b) const noexcept -> std::uint64_t {
        return ankerl::unordered_dense::hash<int>{}(b.m_value);
    }
};

template <typename Map>
void check_consistent(Map const& map, size_t expected_size) {
    REQUIRE(map.size() == expected_size);

    auto iterated = size_t();
    for (auto const& entry : map) {
        (void)entry;
        ++iterated;
    }
    REQUIRE(iterated == expected_size);

    auto findable = size_t();
    for (int i = 0; i < 100; ++i) {
        if (map.find(bomb{i}) != map.end()) {
            ++findable;
        }
    }
    REQUIRE(findable == expected_size);
}

} // namespace

TEST_CASE("erase_survives_a_throwing_move") {
    using map_t = ankerl::unordered_dense::map<bomb, int, bomb_hash>;

    auto map = map_t();
    for (int i = 0; i < 50; ++i) {
        map.try_emplace(bomb{i}, i);
    }
    check_consistent(map, 50);

    // extract(key): the throw happens while moving the value into the returned optional
    bomb::s_armed = true;
    REQUIRE_THROWS_AS(map.extract(bomb{17}), std::runtime_error);
    bomb::s_armed = false;
    check_consistent(map, 49);
    REQUIRE(map.find(bomb{17}) == map.end());

    // extract(iterator), same thing through the other entry point
    auto it = map.find(bomb{33});
    REQUIRE(it != map.end());
    bomb::s_armed = true;
    REQUIRE_THROWS_AS(map.extract(it), std::runtime_error);
    bomb::s_armed = false;
    check_consistent(map, 48);
    REQUIRE(map.find(bomb{33}) == map.end());

    // erasing the last value, the case where nothing has to be moved into the hole
    bomb::s_armed = true;
    REQUIRE_THROWS_AS(map.extract(bomb{49}), std::runtime_error);
    bomb::s_armed = false;
    check_consistent(map, 47);

    // the table still works afterwards
    for (int i = 100; i < 150; ++i) {
        map.try_emplace(bomb{i}, i);
    }
    REQUIRE(map.size() == 97U);
    for (int i = 100; i < 150; ++i) {
        REQUIRE(map.find(bomb{i}) != map.end());
    }
    REQUIRE(map.erase(bomb{0}) == 1U);
    REQUIRE(map.size() == 96U);
}

namespace {

// The usual class with a user written operator= : it may throw, the copy constructor says that it does not.
struct throws_when_assigned {
    int m_value = 0;
    static inline bool s_armed = false; // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)

    throws_when_assigned() = default;
    explicit throws_when_assigned(int value)
        : m_value(value) {}
    throws_when_assigned(throws_when_assigned const&) = default;
    ~throws_when_assigned() = default;
    // NOLINTNEXTLINE(bugprone-unhandled-self-assignment,cert-oop54-cpp)
    auto operator=(throws_when_assigned const& other) -> throws_when_assigned& {
        if (s_armed) {
            throw std::runtime_error("assign");
        }
        m_value = other.m_value;
        return *this;
    }
};

// As above, and copying can throw as well: there is no way to replace a value that cannot throw.
struct throws_when_copied {
    int m_value = 0;
    static inline bool s_armed = false; // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)

    static void check() {
        if (s_armed) {
            throw std::runtime_error("copy");
        }
    }
    throws_when_copied() = default;
    explicit throws_when_copied(int value)
        : m_value(value) {}
    throws_when_copied(throws_when_copied const& other)
        : m_value(other.m_value) {
        check();
    }
    ~throws_when_copied() = default;
    // NOLINTNEXTLINE(bugprone-unhandled-self-assignment,cert-oop54-cpp)
    auto operator=(throws_when_copied const& other) -> throws_when_copied& {
        check();
        m_value = other.m_value;
        return *this;
    }
};

// Every element is found, holds its own value, and is there once.
template <typename Map>
void require_keys_match(Map& map) {
    for (auto const& entry : map) {
        auto const it = map.find(entry.first);
        REQUIRE(it != map.end());
        REQUIRE(&*it == &entry);
        REQUIRE(entry.first == std::to_string(entry.second.m_value));
    }
}

template <typename Map>
auto numbered(int first, int last) -> Map {
    auto map = Map();
    for (int i = first; i < last; ++i) {
        map.try_emplace(std::to_string(i), i);
    }
    return map;
}

} // namespace

// The last element moves into the hole by an assignment of the pair, key first. When the value then threw,
// its key was in the map twice.
TEST_CASE("erase_does_not_assign_a_value_that_may_throw") {
    auto check = [](auto map) {
        throws_when_assigned::s_armed = true;
        REQUIRE(map.erase("0") == 1);
        map.erase(map.begin() + 3);
        throws_when_assigned::s_armed = false;
        REQUIRE(map.size() == 48);
        require_keys_match(map);
    };
    SUBCASE("map") {
        check(numbered<ankerl::unordered_dense::map<std::string, throws_when_assigned>>(0, 50));
    }
    SUBCASE("segmented map") {
        check(numbered<ankerl::unordered_dense::segmented_map<std::string, throws_when_assigned>>(0, 50));
    }
}

TEST_CASE("erase_of_a_value_that_can_only_throw_leaves_a_usable_map") {
    using map_type = ankerl::unordered_dense::map<std::string, throws_when_copied>;
    auto map = numbered<map_type>(0, 50);
    throws_when_copied::s_armed = true;
    REQUIRE_THROWS_AS(map.erase("0"), std::runtime_error);
    throws_when_copied::s_armed = false;
    REQUIRE(map.empty()); // nothing better is possible
    REQUIRE(map.find("7") == map.end());
    map.try_emplace("1", 1);
    REQUIRE(map.size() == 1);
    require_keys_match(map);

    // the last element leaves no hole, so there is nothing to throw
    map = numbered<map_type>(0, 50);
    throws_when_copied::s_armed = true;
    REQUIRE(map.erase("49") == 1);
    throws_when_copied::s_armed = false;
    REQUIRE(map.size() == 49);
    require_keys_match(map);
}

// merge() moves the elements that stay down over the gaps.
TEST_CASE("merge_with_a_value_whose_assignment_throws") {
    SUBCASE("the constructor does not") {
        using map_type = ankerl::unordered_dense::map<std::string, throws_when_assigned>;
        auto target = numbered<map_type>(20, 40);
        auto source = numbered<map_type>(0, 60);
        throws_when_assigned::s_armed = true;
        target.merge(source);
        throws_when_assigned::s_armed = false;
        REQUIRE(target.size() == 60);
        REQUIRE(source.size() == 20);
        require_keys_match(target);
        require_keys_match(source);
    }
    SUBCASE("nor can it be avoided") {
        using map_type = ankerl::unordered_dense::map<std::string, throws_when_copied>;
        auto target = numbered<map_type>(0, 40);
        target.reserve(1000);
        auto source = numbered<map_type>(20, 60);
        throws_when_copied::s_armed = true;
        REQUIRE_THROWS_AS(target.merge(source), std::runtime_error);
        throws_when_copied::s_armed = false;
        require_keys_match(target);
        require_keys_match(source);
        REQUIRE(target.size() == 40);
    }
}
