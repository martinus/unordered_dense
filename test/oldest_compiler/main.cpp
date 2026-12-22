#include <ankerl/realloc_vector.h>
#include <ankerl/small_map.h>
#include <ankerl/unordered_dense.h>

#include <array>
#include <cstdio>
#include <list>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

// Compiled by the "Oldest compiler" CI legs, clang 5 and gcc 7, outside the meson suite: doctest
// and the unit tests need a newer compiler than the header does. What breaks there is the header
// failing to compile (#394: a deduction guide libc++ 5 lacks, a trait clang 5 has no builtin for,
// a defaulted noexcept constructor that compilers before clang 9 and gcc 10 reject), so the
// explicit instantiations below compile every member of the table, not only the ones used here.

namespace ud = ankerl::unordered_dense;

template class ud::detail::
    table<int, int, ud::hash<int>, std::equal_to<int>, std::allocator<std::pair<int, int>>, ud::bucket_type::group>;
template class ud::detail::table<std::string,
                                 int,
                                 ud::hash<std::string>,
                                 std::equal_to<std::string>,
                                 std::allocator<std::pair<std::string, int>>,
                                 ud::bucket_type::group_big>;
template class ud::detail::
    table<int, void, ud::hash<int>, std::equal_to<int>, ud::segmented_vector<int>, ud::bucket_type::group>;
// realloc_vector.h, an opt-in header: its container for a relocatable pair and for a type that is
// not relocatable in any library, which take the two growth paths, and a map on it
template class ud::realloc_vector<std::pair<int, int>>;
template class ud::realloc_vector<std::list<int>>;
template class ud::realloc_vector<std::string>;
template class ud::detail::
    table<int, int, ud::hash<int>, std::equal_to<int>, ud::realloc_vector<std::pair<int, int>>, ud::bucket_type::group>;
// small_map.h, an opt-in header: every member, inline, in a block and as an ordinary map
template class ud::detail::small_table<int, int, 4, ud::hash<int>, std::equal_to<int>, std::allocator<std::pair<int, int>>>;
template class ud::detail::
    small_table<std::string, void, 2, ud::hash<std::string>, std::equal_to<std::string>, std::allocator<std::string>>;
// the trait's specializations for the standard library: fold expressions and the unique_ptr pointer
static_assert(ud::is_trivially_relocatable_v<std::tuple<int, std::unique_ptr<int>, std::optional<std::shared_ptr<int>>>>);
static_assert(ud::is_trivially_relocatable_v<std::variant<int, std::weak_ptr<int>>>);
static_assert(ud::is_trivially_relocatable_v<std::array<std::unique_ptr<int>, 2>>);
static_assert(!ud::is_trivially_relocatable_v<std::variant<int, std::list<int>>>);
// libstdc++ 7 and libc++ 5, no debug mode: a vector is its pointers and its std::allocator
static_assert(ud::is_trivially_relocatable_v<std::vector<int>>);

auto main() -> int {
    // keys past 192 bytes take the long path of hash_bytes
    auto map = ud::map<std::string, int>();
    for (int i = 0; i < 10000; ++i) {
        map[std::to_string(i) + std::string(200, 'x')] = i;
    }
    for (int i = 0; i < 10000; i += 2) {
        map.erase(std::to_string(i) + std::string(200, 'x'));
    }

    auto set = ud::set<int>{1, 2, 3};
    auto segmented = ud::segmented_map<int, int>();
    for (int i = 0; i < 1000; ++i) {
        segmented[i] = i;
    }

    auto ints = ud::map<int, int>();
    for (int i = 0; i < 1000; ++i) {
        ints[i] = 2 * i;
    }
    auto const view = ud::map_view<int, int>({ints.values().data(), ints.size()}, ints.index(), ud::trust::checked);

    auto reallocs = ud::realloc_map<int, int>();
    for (int i = 0; i < 1000; ++i) {
        reallocs[i] = i;
    }
    auto strings = ud::realloc_vector<std::string>();
    for (int i = 0; i < 100; ++i) {
        strings.emplace_back(std::to_string(i));
    }

    auto small = ud::small_map<std::string, int>();
    for (int i = 0; i < 100; ++i) {
        small[std::to_string(i)] = i;
    }

    if (map.size() != 5000 || !map.contains("1" + std::string(200, 'x')) || set.size() != 3 || segmented.size() != 1000 ||
        view.size() != 1000 || view.at(500) != 1000 || reallocs.size() != 1000 || reallocs.at(999) != 999 ||
        strings.size() != 100 || strings[99] != "99" || small.size() != 100 || small.at("99") != 99) {
        std::puts("unexpected result");
        return 1;
    }
    std::puts("ok");
    return 0;
}
