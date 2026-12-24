#pragma once

#include <ankerl/realloc_vector.h>
#include <ankerl/unordered_dense.h>

#include <app/doctest.h>
#include <app/type_zoo.h>

#include <array>
#include <cstddef>
#include <iterator>
#include <stdexcept>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

// Every public function of the map and the set, on each of the types of app/type_zoo.h. The other tests ask much of an
// operation and little of a type: nearly all of them use int and std::string. So bugs that need an unusual type stayed
// until somebody used one (the bug hunt of 2026-12-24).
//
// What is right is asked from a std::unordered_map<int, int> of the numbers that the keys and values were made from. A
// new public function belongs in here, a new kind of type in the zoo. unit/type_matrix_*.cpp run it, in three files
// because each table is a few seconds of compile time.
namespace test::type_matrix {

namespace ud = ankerl::unordered_dense;

using reference = std::unordered_map<int, int>;

template <typename Table>
constexpr bool is_map = !std::is_same_v<typename Table::key_type, typename Table::value_type>;

template <typename Table>
constexpr bool is_copyable = std::is_copy_constructible_v<typename Table::value_type>;

template <typename Zoo>
using detect_make_other = decltype(Zoo::make_other(0));

template <typename Table>
[[nodiscard]] auto make_table() -> Table {
    using hash = typename Table::hasher;
    using equal = typename Table::key_equal;
    if constexpr (std::is_default_constructible_v<hash>) {
        return Table(0);
    } else {
        return Table(0, hash(7), equal(7));
    }
}

template <typename Table>
[[nodiscard]] auto key_of(typename Table::value_type const& value) -> typename Table::key_type const& {
    if constexpr (is_map<Table>) {
        return value.first;
    } else {
        return value;
    }
}

template <typename Zoo, typename Table>
[[nodiscard]] auto make_value(int i) -> typename Table::value_type {
    if constexpr (is_map<Table>) {
        return typename Table::value_type(Zoo::make_key(i), Zoo::make_mapped(i));
    } else {
        return Zoo::make_key(i);
    }
}

template <typename Zoo, typename Table>
[[nodiscard]] auto number_of(typename Table::value_type const& value) -> int {
    if constexpr (is_map<Table>) {
        return Zoo::mapped_id(value.second);
    } else {
        return Zoo::key_id(value);
    }
}

// Which number value i of a table made by filled() has. Not always i: a mapped type need not be able to hold each int.
template <typename Zoo, typename Table>
[[nodiscard]] auto mapped_number(int i) -> int {
    return number_of<Zoo, Table>(make_value<Zoo, Table>(i));
}

template <typename Zoo, typename Table>
void require_holds(Table const& table, reference const& ref) {
    REQUIRE(table.size() == ref.size());
    REQUIRE(table.empty() == ref.empty());
    REQUIRE(table.verify(ud::verify_level::full));
    auto num_wrong = 0;
    for (auto it = table.begin(); it != table.end(); ++it) {
        auto const& key = key_of<Table>(*it);
        auto const in_ref = ref.find(Zoo::key_id(key));
        num_wrong += in_ref == ref.end() || in_ref->second != number_of<Zoo, Table>(*it) || table.find(key) != it ? 1 : 0;
    }
    REQUIRE(num_wrong == 0);
    for (int i = 0; i < Zoo::num_keys; ++i) {
        num_wrong += table.count(Zoo::make_key(i)) != ref.count(i) ? 1 : 0;
    }
    REQUIRE(num_wrong == 0);
}

// The keys 0, step, 2 * step, ... each with the value of the same number.
template <typename Zoo, typename Table>
[[nodiscard]] auto filled(int step, reference& ref) -> Table {
    auto table = make_table<Table>();
    ref.clear();
    for (int i = 0; i < Zoo::num_keys; i += step) {
        table.insert(make_value<Zoo, Table>(i));
        ref.emplace(i, mapped_number<Zoo, Table>(i));
    }
    return table;
}

template <typename Zoo, typename Table>
void check_insert() {
    using value_type = typename Table::value_type;
    auto table = make_table<Table>();
    auto ref = reference();
    // every way of inserting in turn; twice, so that each also meets a key that is there
    for (int round = 0; round < 2; ++round) {
        for (int i = 0; i < Zoo::num_keys; ++i) {
            auto const is_new = ref.emplace(i, mapped_number<Zoo, Table>(i)).second;
            auto value = make_value<Zoo, Table>(i);
            switch ((i + round) % 6) {
            case 0:
                REQUIRE(table.insert(std::move(value)).second == is_new);
                break;
            case 1:
                REQUIRE(table.emplace(std::move(value)).second == is_new);
                break;
            case 2:
                table.insert(table.cbegin(), std::move(value));
                break;
            case 3:
                table.emplace_hint(table.cbegin(), std::move(value));
                break;
            case 4:
                if constexpr (is_copyable<Table>) {
                    value_type const& lvalue = value;
                    REQUIRE(table.insert(lvalue).second == is_new);
                    table.insert(table.cbegin(), lvalue);
                    REQUIRE(!table.emplace(lvalue).second);
                } else {
                    REQUIRE(table.insert(std::move(value)).second == is_new);
                }
                break;
            default: {
                auto values = std::array<value_type, 1>{std::move(value)};
                table.insert(std::make_move_iterator(values.begin()), std::make_move_iterator(values.end()));
                break;
            }
            }
        }
        require_holds<Zoo>(table, ref);
    }
}

template <typename Zoo, typename Table>
void check_insert_map() {
    auto table = make_table<Table>();
    auto ref = reference();
    for (int round = 0; round < 3; ++round) {
        for (int i = 0; i < Zoo::num_keys; ++i) {
            auto const is_new = ref.count(i) == 0;
            auto key = Zoo::make_key(i);
            auto const& const_key = key;
            auto const number = i == 0 ? 0 : i - 1;
            auto const mapped_new = mapped_number<Zoo, Table>(number);
            switch ((i + round) % 5) {
            case 0:
                REQUIRE(table.insert_or_assign(std::move(key), Zoo::make_mapped(number)).second == is_new);
                ref[i] = mapped_new;
                break;
            case 1:
                REQUIRE(table.try_emplace(std::move(key), Zoo::make_mapped(number)).second == is_new);
                ref.emplace(i, mapped_new);
                break;
            case 2:
                table[std::move(key)] = Zoo::make_mapped(i);
                table.insert_or_assign(table.cbegin(), Zoo::make_key(i), Zoo::make_mapped(number));
                ref[i] = mapped_new;
                break;
            case 3:
                table.try_emplace(table.cbegin(), std::move(key), Zoo::make_mapped(number));
                ref.emplace(i, mapped_new);
                break;
            default:
                if constexpr (std::is_copy_constructible_v<typename Table::key_type>) {
                    table.try_emplace(const_key, Zoo::make_mapped(i));
                    table.insert_or_assign(const_key, Zoo::make_mapped(i));
                    table[const_key] = Zoo::make_mapped(number);
                    ref[i] = mapped_new;
                } else {
                    table.emplace(std::piecewise_construct,
                                  std::forward_as_tuple(std::move(key)),
                                  std::forward_as_tuple(Zoo::make_mapped(number)));
                    ref.emplace(i, mapped_new);
                }
                break;
            }
        }
        require_holds<Zoo>(table, ref);
    }
}

template <typename Zoo, typename Table>
void check_lookup() {
    auto ref = reference();
    auto table = filled<Zoo, Table>(2, ref);
    auto const& const_table = table;
    for (int i = 0; i < Zoo::num_keys; ++i) {
        auto const key = Zoo::make_key(i);
        auto const is_in = ref.count(i) != 0;
        auto const hash = table.hash_for(key);
        REQUIRE(table.contains(key) == is_in);
        REQUIRE(table.contains(key, hash) == is_in);
        REQUIRE(table.count(key, hash) == (is_in ? 1U : 0U));
        REQUIRE((table.find(key) != table.end()) == is_in);
        REQUIRE((const_table.find(key) != const_table.end()) == is_in);
        REQUIRE(table.find(key, hash) == table.find(key));
        REQUIRE(const_table.find(key, hash) == const_table.find(key));
        REQUIRE(table.equal_range(key).first == table.find(key));
        REQUIRE(const_table.equal_range(key, hash).first == const_table.find(key));
        REQUIRE(std::distance(table.equal_range(key).first, table.equal_range(key).second) == (is_in ? 1 : 0));
        if constexpr (is_map<Table>) {
            if (is_in) {
                REQUIRE(Zoo::mapped_id(table.at(key)) == ref[i]);
                REQUIRE(Zoo::mapped_id(const_table.at(key, hash)) == ref[i]);
            } else {
                REQUIRE_THROWS_AS(static_cast<void>(table.at(key)), std::out_of_range);
            }
        }
    }

    auto keys = std::vector<typename Table::key_type>();
    for (int i = 0; i < Zoo::num_keys; ++i) {
        keys.push_back(Zoo::make_key(i));
    }
    auto num_visited = std::size_t();
    auto visitor = [&](auto const& value) {
        num_visited += ref.count(Zoo::key_id(key_of<Table>(value)));
    };
    REQUIRE(table.visit(keys.begin(), keys.end(), visitor) == ref.size());
    REQUIRE(const_table.visit(keys.cbegin(), keys.cend(), visitor) == ref.size());
    REQUIRE(num_visited == 2U * ref.size());
}

template <typename Zoo, typename Table>
void check_erase() {
    auto ref = reference();
    auto table = filled<Zoo, Table>(1, ref);
    for (int i = 0; i < Zoo::num_keys; ++i) {
        auto const key = Zoo::make_key(i);
        switch (i % 5) {
        case 0:
            REQUIRE(table.erase(key) == 1);
            REQUIRE(table.erase(key) == 0);
            break;
        case 1:
            table.erase(table.find(key));
            break;
        case 2: {
            auto const value = table.extract(key);
            REQUIRE(value.has_value());
            REQUIRE(Zoo::key_id(key_of<Table>(*value)) == i);
            REQUIRE(!table.extract(key).has_value());
            break;
        }
        case 3: {
            auto const value = table.extract(table.find(key));
            REQUIRE(Zoo::key_id(key_of<Table>(value)) == i);
            break;
        }
        default:
            continue;
        }
        ref.erase(i);
    }
    require_holds<Zoo>(table, ref);

    auto const is_even = [](typename Table::value_type const& value) {
        return Zoo::key_id(key_of<Table>(value)) % 2 == 0;
    };
    auto num_even = std::size_t();
    for (int i = 0; i < Zoo::num_keys; i += 2) {
        num_even += ref.erase(i);
    }
    REQUIRE(std::erase_if(table, is_even) == num_even);
    require_holds<Zoo>(table, ref);

    auto const middle = static_cast<std::ptrdiff_t>(table.size() / 2);
    for (auto it = table.cbegin() + middle; it != table.cend(); ++it) {
        ref.erase(Zoo::key_id(key_of<Table>(*it)));
    }
    auto const after = table.erase(table.cbegin() + middle, table.cend());
    REQUIRE(after == table.end());
    require_holds<Zoo>(table, ref);

    table.clear(ud::clear_mode::sparse);
    require_holds<Zoo>(table, reference());
    table.insert(make_value<Zoo, Table>(0));
    table.clear();
    require_holds<Zoo>(table, reference());
}

template <typename Zoo, typename Table>
void check_whole_table() {
    auto ref = reference();
    auto table = filled<Zoo, Table>(2, ref);
    auto other_ref = reference();

    table.reserve(1000);
    REQUIRE(table.bucket_count() >= 1000);
    require_holds<Zoo>(table, ref);
    table.max_load_factor(0.5F);
    table.rehash(0);
    REQUIRE(table.load_factor() <= table.max_load_factor());
    REQUIRE(table.index_bytes() > 0);
    REQUIRE(table.values().size() == ref.size());
    require_holds<Zoo>(table, ref);

    // move and swap
    auto moved = Table(std::move(table));
    require_holds<Zoo>(moved, ref);
    table = std::move(moved); // NOLINT(bugprone-use-after-move,hicpp-invalid-access-moved)
    require_holds<Zoo>(table, ref);
    auto other = filled<Zoo, Table>(3, other_ref);
    table.swap(other);
    require_holds<Zoo>(table, other_ref);
    require_holds<Zoo>(other, ref);
    using std::swap;
    swap(table, other);
    require_holds<Zoo>(table, ref);

    // merge: what is in both stays
    table.merge(other);
    auto rest = reference();
    for (auto const& [key, value] : other_ref) {
        if (!ref.emplace(key, value).second) {
            rest.emplace(key, value);
        }
    }
    require_holds<Zoo>(table, ref);
    require_holds<Zoo>(other, rest);
    table.merge(std::move(other));

    // out and in again
    auto values = std::move(table).extract();
    require_holds<Zoo>(table, reference()); // NOLINT(bugprone-use-after-move,hicpp-invalid-access-moved)
    values.emplace_back(make_value<Zoo, Table>(0));
    values.emplace_back(make_value<Zoo, Table>(1));
    ref.emplace(1, mapped_number<Zoo, Table>(1));
    table.replace(std::move(values));
    require_holds<Zoo>(table, ref);

    static_assert(std::is_same_v<typename Table::key_type, typename Zoo::key>);
    using hash = typename Table::hasher;
    using equal = typename Table::key_equal;
    static_assert(!std::is_nothrow_move_constructible_v<Table> ||
                  (std::is_nothrow_move_constructible_v<hash> && std::is_nothrow_move_constructible_v<equal>));
    static_assert(!std::is_nothrow_move_assignable_v<Table> ||
                  (std::is_nothrow_move_assignable_v<hash> && std::is_nothrow_move_assignable_v<equal>));
}

template <typename Zoo, typename Table>
void check_copy() {
    auto ref = reference();
    auto const table = filled<Zoo, Table>(2, ref);
    auto copy = table;
    require_holds<Zoo>(copy, ref);
    REQUIRE(copy == table);
    copy.erase(Zoo::make_key(0));
    REQUIRE(copy.size() + 1 == table.size());
    copy = table;
    require_holds<Zoo>(copy, ref);
    require_holds<Zoo>(Table(table, table.get_allocator()), ref);

    auto range = make_table<Table>();
    range.insert(table.begin(), table.end());
    require_holds<Zoo>(range, ref);
    range.insert({*table.begin(), *table.begin()});
    require_holds<Zoo>(range, ref);
    if constexpr (std::is_default_constructible_v<typename Table::hasher>) {
        require_holds<Zoo>(Table(table.begin(), table.end()), ref);
        auto list = Table({*table.begin()});
        REQUIRE(list.size() == 1);
        list = {*table.begin(), *table.begin()};
        REQUIRE(list.size() == 1);
    }
}

template <typename Zoo, typename Table>
void check_view() {
    auto ref = reference();
    auto const table = filled<Zoo, Table>(2, ref);
    static_assert(noexcept(table.view()) == (std::is_nothrow_copy_constructible_v<typename Table::hasher> &&
                                             std::is_nothrow_copy_constructible_v<typename Table::key_equal>));
    require_holds<Zoo>(table.view(), ref);
}

template <typename Zoo, typename Table>
void check_replace_key() {
    auto ref = reference();
    auto table = filled<Zoo, Table>(2, ref);
    for (int i = 0; i + 1 < Zoo::num_keys; i += 4) {
        auto const it = table.find(Zoo::make_key(i));
        REQUIRE(table.replace_key(it, Zoo::make_key(i + 1)).second);
        ref.emplace(i + 1, is_map<Table> ? ref[i] : i + 1);
        ref.erase(i);
        // and one that is there
        if (i + 2 < Zoo::num_keys) {
            auto const [existing, is_replaced] = table.replace_key(it, Zoo::make_key(i + 2));
            REQUIRE(!is_replaced);
            REQUIRE(existing == table.find(Zoo::make_key(i + 2)));
        }
    }
    require_holds<Zoo>(table, ref);
}

// With something that converts to the key, everything answers as with the key, and takes nothing out of it if it fails.
template <typename Zoo, typename Table>
void check_other_type() {
    using other = decltype(Zoo::make_other(0));
    auto ref = reference();
    auto table = filled<Zoo, Table>(2, ref);
    auto others = std::vector<other>();
    for (int i = 0; i < Zoo::num_keys; ++i) {
        others.push_back(Zoo::make_other(i));
        REQUIRE(table.count(others.back()) == ref.count(i));
        REQUIRE((table.find(others.back()) != table.end()) == (ref.count(i) != 0));
    }
    auto const untouched = others;
    auto const visitor = [](auto const& /*value*/) {
    };
    REQUIRE(table.visit(others.begin(), others.end(), visitor) == ref.size());
    REQUIRE(table.visit(std::make_move_iterator(others.begin()), std::make_move_iterator(others.end()), visitor) ==
            ref.size());
    REQUIRE(others == untouched);

    for (int i = 0; i + 2 < Zoo::num_keys; i += 4) {
        auto const it = table.find(Zoo::make_key(i));
        REQUIRE(!table.replace_key(it, std::move(others[static_cast<std::size_t>(i + 2)])).second);
        REQUIRE(table.replace_key(it, others[static_cast<std::size_t>(i + 1)]).second);
        ref.emplace(i + 1, is_map<Table> ? ref[i] : i + 1);
        ref.erase(i);
    }
    REQUIRE(others == untouched);
    require_holds<Zoo>(table, ref);

    for (int i = 0; i < Zoo::num_keys; ++i) {
        REQUIRE(table.erase(others[static_cast<std::size_t>(i)]) == ref.erase(i));
    }
    REQUIRE(table.empty());
}

template <typename Zoo, typename Table>
void check_table() {
    check_insert<Zoo, Table>();
    check_lookup<Zoo, Table>();
    check_erase<Zoo, Table>();
    check_whole_table<Zoo, Table>();
    check_replace_key<Zoo, Table>();
    if constexpr (is_map<Table>) {
        check_insert_map<Zoo, Table>();
    }
    if constexpr (is_copyable<Table>) {
        check_copy<Zoo, Table>();
    }
    if constexpr (!std::is_same_v<typename Table::value_container_type, ud::segmented_vector<typename Table::value_type>>) {
        check_view<Zoo, Table>();
    }
    if constexpr (ud::detail::is_detected_v<detect_make_other, Zoo>) {
        check_other_type<Zoo, Table>();
    }
}

template <typename Zoo>
constexpr bool fits_realloc_vector =
    alignof(typename Zoo::key) <= alignof(std::max_align_t) && alignof(typename Zoo::mapped) <= alignof(std::max_align_t);

template <typename Zoo>
void check_map_and_set() {
    using key = typename Zoo::key;
    using hash = typename Zoo::hash;
    using equal = typename Zoo::equal;
    check_table<Zoo, ud::map<key, typename Zoo::mapped, hash, equal>>();
    // set<bool> has a std::vector<bool> for its values, and doc/usage.md says what that cannot do.
    if constexpr (!std::is_same_v<key, bool>) {
        check_table<Zoo, ud::set<key, hash, equal>>();
    }
}

// For a type that asks something of the container that holds it. Mostly with sets, because a map's container holds pairs
// and not the type itself.
template <typename Zoo>
void check_all_containers() {
    using key = typename Zoo::key;
    using hash = typename Zoo::hash;
    using equal = typename Zoo::equal;
    check_map_and_set<Zoo>();
    check_table<Zoo, ud::segmented_set<key, hash, equal>>();
    if constexpr (fits_realloc_vector<Zoo>) {
        check_table<Zoo, ud::realloc_set<key, hash, equal>>();
        check_table<Zoo, ud::realloc_map<key, typename Zoo::mapped, hash, equal>>();
    }
}

} // namespace test::type_matrix
