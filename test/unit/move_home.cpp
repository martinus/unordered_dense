#include <ankerl/unordered_dense.h>

#include <app/doctest.h>

#include <cstddef> // for size_t
#include <cstdint> // for uint64_t
#include <cstdlib> // for strtoull
#include <string>  // for string, to_string
#include <vector>  // for vector

// A mutating hit on an entry sitting past its home group moves it home when there is room. This
// churns like erase_churn does, at a fixed size with the index never rebuilt, and touches a live
// key through operator[] every cycle so that entries keep moving; then asks for every live key
// and its value, which is what a slot that moved to the wrong lane, kept a stale copy behind, or
// took a counter down that it never put up would break.
TEST_CASE("move_home_keeps_every_live_key_and_value") {
    using map_t = ankerl::unordered_dense::map<uint64_t, uint64_t>;

    uint64_t state = 0x9E3779B97F4A7C15;
    auto next = [&state] {
        state += 0x9E3779B97F4A7C15;
        auto z = state;
        z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9;
        z = (z ^ (z >> 27U)) * 0x94D049BB133111EB;
        return z ^ (z >> 31U);
    };

    map_t map;
    map.reserve(3200);
    auto const buckets = map.bucket_count();
    REQUIRE(buckets == 4096U);

    std::vector<uint64_t> live;
    std::vector<uint64_t> bumps; // how often operator[] has touched live[i]
    while (live.size() < 3250) { // load 0.79 of the 0.8 maximum
        auto const key = next();
        if (map.try_emplace(key, ~key).second) {
            live.push_back(key);
            bumps.push_back(0);
        }
    }

    size_t constexpr cycles = 200000;
    size_t constexpr check_every = 8192;
    for (size_t cycle = 0; cycle < cycles; ++cycle) {
        auto const victim = static_cast<size_t>(next() % live.size());
        auto const gone = live[victim];
        REQUIRE(map.erase(gone) == 1U);
        live[victim] = live.back();
        bumps[victim] = bumps.back();
        live.pop_back();
        bumps.pop_back();

        auto const touched = static_cast<size_t>(next() % live.size());
        map[live[touched]] += 1;
        ++bumps[touched];

        auto const fresh = next();
        REQUIRE(map.try_emplace(fresh, ~fresh).second);
        live.push_back(fresh);
        bumps.push_back(0);

        if (cycle % check_every == check_every - 1) {
            INFO("after ", cycle + 1, " cycles");
            REQUIRE(map.size() == live.size());
            REQUIRE(map.bucket_count() == buckets);
            for (size_t i = 0; i < live.size(); ++i) {
                auto it = map.find(live[i]);
                REQUIRE(it != map.end());
                REQUIRE(it->second == ~live[i] + bumps[i]);
            }
            REQUIRE(map.find(gone) == map.end());
        }
    }
    for (auto const key : live) {
        REQUIRE(map.erase(key) == 1U);
    }
    REQUIRE(map.empty());
}

// The same, steered: with the identity hash the group is the top bits of the key and the
// fingerprint the low byte, so a group can be filled on purpose, one more key sent past it, the
// room made, and the move provoked -- and then the key must still be there once everything that
// was in its way is gone.
namespace {
struct identity {
    using is_avalanching = void;
    auto operator()(uint64_t k) const -> uint64_t {
        return k;
    }
};
} // namespace

TEST_CASE("move_home_after_the_home_group_empties") {
    using map_t = ankerl::unordered_dense::map<uint64_t, uint64_t, identity>;

    map_t map;
    map.reserve(1000); // 2048 slots, 128 groups: the group is key >> 57
    auto const buckets = map.bucket_count();
    REQUIRE(buckets == 2048U);
    auto const in_group = [](uint64_t group, uint64_t low) {
        return (group << 57U) | low;
    };

    // sixteen fillers fill group 5; the seventeenth goes past it
    for (uint64_t i = 0; i < 16; ++i) {
        map.try_emplace(in_group(5, 0x100 + i), i);
    }
    auto const displaced = in_group(5, 0x77);
    map.try_emplace(displaced, 99);
    REQUIRE(map.size() == 17);

    // room at home, then a mutating hit to move it, then everything else out of the way
    REQUIRE(map.erase(in_group(5, 0x100)) == 1U);
    map[displaced] += 1;
    REQUIRE(map.find(displaced)->second == 100);
    for (uint64_t i = 1; i < 16; ++i) {
        REQUIRE(map.erase(in_group(5, 0x100 + i)) == 1U);
    }
    REQUIRE(map.size() == 1);
    REQUIRE(map.find(displaced)->second == 100);
    REQUIRE(map.bucket_count() == buckets);

    // and it can be erased and reinserted like any other key
    REQUIRE(map.erase(displaced) == 1U);
    REQUIRE(map.empty());
    REQUIRE(map.try_emplace(displaced, 1).second);
    REQUIRE(map.contains(displaced));
}

namespace {

// A string key, so the map keeps its back slot hint, whose hash is the number the string spells: the
// key says which group it belongs to, the way erase_uncounts.cpp's keys do for integers.
struct spelled_hash {
    using is_avalanching = void;

    [[nodiscard]] auto operator()(std::string const& key) const noexcept -> std::uint64_t {
        return std::strtoull(key.c_str(), nullptr, 10);
    }
};

} // namespace

// The hint names the slot the last insert used. A move_home can empty that slot without an erase
// clearing the hint, and an empty slot keeps the index it held, so the hint then names back()'s index
// in a slot that no longer points at it -- while the slot that does is in back()'s home group. The
// backfill must see the slot is empty and hash instead, or it repoints the empty slot and leaves the
// real one naming a value that is about to be popped.
TEST_CASE("move_home_vacates_the_hinted_slot") {
    using map_t = ankerl::unordered_dense::map<std::string, std::uint64_t, spelled_hash>;
    auto map = map_t();
    map.reserve(64);
    auto const groups = map.bucket_count() / 16U;
    REQUIRE(groups >= 8U);
    auto shift = 64U;
    for (auto g = groups; g > 1; g /= 2) {
        --shift;
    }
    auto key = [shift](std::uint64_t home, std::uint64_t id) {
        return std::to_string((home << shift) | (id << 8U) | 1U);
    };
    auto const bucket_count = map.bucket_count();

    // Group 2 full of its own, then y homed there spills into group 3, the next on its sequence.
    for (std::uint64_t id = 0; id < 16; ++id) {
        map[key(2, id)] = id;
    }
    auto const y = key(2, 100);
    map[y] = 100;
    // Group 3 filled up behind y.
    for (std::uint64_t id = 0; id < 15; ++id) {
        map[key(3, id)] = 200 + id;
    }
    // Room in group 2 again, then x homed at the full group 3 goes to group 4: the hint names x's slot.
    REQUIRE(map.erase(key(2, 0)) == 1U);
    auto const x = key(3, 100);
    map[x] = 300;
    REQUIRE(map.values().back().first == x);

    // Writing hits: y moves home to group 2, which frees a lane in group 3, and x moves into it. x's
    // slot in group 4 is empty now and still holds x's index.
    map[y] += 1;
    map[x] += 1;

    // The backfill moves x, the last value, into the hole.
    REQUIRE(map.erase(key(2, 5)) == 1U);
    REQUIRE(map.bucket_count() == bucket_count);

    REQUIRE(map.size() == 31U);
    REQUIRE(map.at(x) == 301U);
    REQUIRE(map.at(y) == 101U);
    for (std::uint64_t id = 1; id < 16; ++id) {
        if (id != 5) {
            REQUIRE(map.at(key(2, id)) == id);
        }
    }
    for (std::uint64_t id = 0; id < 15; ++id) {
        REQUIRE(map.at(key(3, id)) == 200 + id);
    }
}
