#include <cassert>
#include <cstdint>
#include <string>
#include <type_traits>
#include <vector>

import ankerl.unordered_dense;

// A module consumer has to be able to *specialize* the trait, not merely read it -- that is what
// the export is for, and it is the whole mechanism for a hash that cannot be edited.
struct unedited_hash {
    auto operator()(int x) const noexcept -> std::uint64_t {
        return static_cast<std::uint64_t>(x);
    }
};

struct untouched_hash {
    auto operator()(int x) const noexcept -> std::uint64_t {
        return static_cast<std::uint64_t>(x);
    }
};

template <>
struct ankerl::unordered_dense::hash_is_avalanching<unedited_hash> : std::true_type {};

int main() {
    ankerl::unordered_dense::map<std::string, int> m;
    m["24535"] = 4;
    assert(m.size() == 1);

    auto h_int = ankerl::unordered_dense::hash<int>();
    assert(h_int(123) != 123);

    auto h_str = ankerl::unordered_dense::hash<std::string>();
    assert(h_str("123") != 123);

    auto h_ptr = ankerl::unordered_dense::hash<int*>();
    int i = 0;
    assert(h_ptr(&i) != 0);

    static_assert(ankerl::unordered_dense::hash_is_avalanching_v<ankerl::unordered_dense::hash<std::string>>);
    static_assert(ankerl::unordered_dense::hash_is_avalanching_v<unedited_hash>);   // via the specialization below
    static_assert(!ankerl::unordered_dense::hash_is_avalanching_v<untouched_hash>); // nothing said about it
    ankerl::unordered_dense::
        map<std::string, int, ankerl::unordered_dense::require_avalanching<ankerl::unordered_dense::hash<std::string>>>
            required;
    required["24535"] = 4;
    assert(required.size() == 1);

    // Everything else a caller names on the public API: clear(clear_mode), and loading a map from
    // its values and its index, owning or as a view, checked or trusted, then verified.
    using map_t = ankerl::unordered_dense::map<std::uint64_t, std::uint64_t>;
    auto src = map_t();
    for (std::uint64_t k = 0; k < 100; ++k) {
        src[k] = k * 3;
    }
    auto index = src.index();
    auto loaded = map_t(map_t::value_container_type(src.values()),
                        map_t::index_view(index.data(), index.size()),
                        ankerl::unordered_dense::trust::checked);
    assert(loaded.size() == 100 && loaded.at(42) == 126);
    assert(loaded.verify(ankerl::unordered_dense::verify_level::full));

    auto const& values = src.values();
    auto view = ankerl::unordered_dense::map_view<std::uint64_t, std::uint64_t>(
        {values.data(), values.size()}, {index.data(), index.size()}, ankerl::unordered_dense::trust::unchecked);
    assert(view.contains(99) && !view.contains(100));

    auto keys = std::vector<std::uint64_t>{1, 2, 3};
    auto set = ankerl::unordered_dense::set<std::uint64_t>(keys.begin(), keys.end());
    auto set_index = set.index();
    auto set_view = ankerl::unordered_dense::set_view<std::uint64_t>({set.values().data(), set.values().size()},
                                                                     {set_index.data(), set_index.size()},
                                                                     ankerl::unordered_dense::trust::checked);
    assert(set_view.count(2) == 1);

    loaded.clear(ankerl::unordered_dense::clear_mode::sparse);
    assert(loaded.empty());

    static_assert(ankerl::unordered_dense::default_segment_size_bytes == 4096);
    auto seg = ankerl::unordered_dense::segmented_vector<int>();
    seg.emplace_back(1);
    assert(seg.size() == 1);
}
