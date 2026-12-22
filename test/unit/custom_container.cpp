#include <ankerl/unordered_dense.h>

#if ANKERL_UNORDERED_DENSE_HAS_BOOST
#    include <boost/container/deque.hpp>
#endif

#include <app/doctest.h>

#include <deque>

static_assert(
    ankerl::unordered_dense::detail::is_detected_v<ankerl::unordered_dense::detail::detect_iterator, std::deque<int>>);

static_assert(
    !ankerl::unordered_dense::detail::is_detected_v<ankerl::unordered_dense::detail::detect_iterator, std::allocator<int>>);

TEST_CASE_MAP("custom_container",
              int,
              std::string,
              ankerl::unordered_dense::hash<int>,
              std::equal_to<int>,
              std::deque<std::pair<int, std::string>>) {
    auto map = map_t();

    for (int i = 0; i < 10; ++i) {
        map[i] = std::to_string(i);
    }

    REQUIRE(std::is_same_v<std::deque<std::pair<int, std::string>>, typename map_t::value_container_type>);
    std::deque<std::pair<int, std::string>> const container = std::move(map).extract();

    auto m2 = map_t();
    // we allow use-after-move
    m2 = map; // NOLINT(bugprone-use-after-move,hicpp-invalid-access-moved)

    auto map2 = map;
    std::swap(map2, map);
}

#if ANKERL_UNORDERED_DENSE_HAS_BOOST

// Its iterator minus its const_iterator does not exist.
TEST_CASE("custom_container_boost_deque") {
    using map_type = ankerl::unordered_dense::
        map<int, int, ankerl::unordered_dense::hash<int>, std::equal_to<int>, boost::container::deque<std::pair<int, int>>>;
    auto map = map_type();
    for (int i = 0; i < 100; ++i) {
        map[i] = i;
    }
    map.erase(map.begin());
    map.erase(map.cbegin());
    map.erase(map.begin() + 1, map.begin() + 4);
    REQUIRE(map.extract(map.begin()).second < 100);
    REQUIRE(map.size() == 94);
    REQUIRE(std::erase_if(map, [](auto const& entry) {
                return entry.second % 2 == 0;
            }) > 0);
    auto const replaced = map.replace_key(map.begin(), 1000);
    REQUIRE(replaced.second);
    REQUIRE(map.contains(1000));
    for (auto const& entry : map) {
        REQUIRE(entry.second % 2 == 1);
        REQUIRE(map.find(entry.first) != map.end());
    }
    map.rehash(0);
    auto copy = map;
    REQUIRE(copy == map);
}

#endif
