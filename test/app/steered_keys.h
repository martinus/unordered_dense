#pragma once

#include <cstddef>
#include <cstdint>
#include <tuple>
#include <vector>

// Keys that spell out where they go, for a map whose hash returns the key (test::identity_hash or one that also counts
// or throws), and what a test of the index needs to know about its layout. No assertions here, see app/hashers.h.
namespace test {

// table::clear_per_entry_groups
inline constexpr std::size_t clear_per_entry_groups = 16;

template <typename Map>
auto num_groups(Map const& map) -> std::size_t {
    return map.bucket_count() / std::tuple_size_v<decltype(Map::bucket_type::m_fingerprints)>;
}

// `home` is the group, the low byte the fingerprint, `id` only makes keys distinct.
struct steered_key_maker {
    unsigned shift;

    [[nodiscard]] auto operator()(std::uint64_t home, std::uint64_t id, std::uint64_t fingerprint) const -> std::uint64_t {
        return (home << shift) | (id << 8U) | fingerprint;
    }
};

template <typename Map>
auto steered_keys(Map const& map) -> steered_key_maker {
    auto shift = 64U;
    for (auto groups = num_groups(map); groups > 1; groups /= 2) {
        --shift;
    }
    return steered_key_maker{shift};
}

// No fingerprint and no counter set anywhere: what a fresh array and a full reset both are.
template <typename Map>
auto index_is_empty(Map const& map) -> bool {
    auto const idx = map.index();
    for (std::size_t i = 0; i < idx.size(); ++i) {
        auto const& block = idx.data()[i];
        for (auto fp : block.m_fingerprints) {
            if (fp != 0) {
                return false;
            }
        }
        for (auto c : block.m_overflows) {
            if (c != 0) {
                return false;
            }
        }
    }
    return true;
}

inline constexpr std::uint64_t crowded_fp = 0x11;
inline constexpr std::uint64_t crowded_home = 3;
inline constexpr std::uint64_t crowded_overflowers = 3; // homed in a full group, so placed in the next one

// A full home group, three keys of the same class that overflowed past it, and a few ordinary ones.
inline auto crowded_keys(steered_key_maker const& key) -> std::vector<std::uint64_t> {
    auto keys = std::vector<std::uint64_t>();
    for (std::uint64_t i = 0; i < 16 + crowded_overflowers; ++i) {
        keys.push_back(key(crowded_home, i, crowded_fp));
    }
    for (std::uint64_t i = 0; i < 5; ++i) {
        keys.push_back(key(100 + (i * 7), 50 + i, 0x20 + i));
    }
    return keys;
}

} // namespace test
