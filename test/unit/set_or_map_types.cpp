#include <ankerl/realloc_vector.h>
#include <ankerl/unordered_dense.h>

#include <cstddef>     // for size_t
#include <functional>  // for equal_to
#include <memory>      // for allocator
#include <type_traits> // for is_same_v
#include <utility>     // for pair, declval

// There is no TEST_CASE here: the static_asserts are the test, and they run at compile time.
//
// Scoped in a namespace of its own because these are as generic as names get -- `set1_t`, `map2_t`
// -- and at file scope they are visible to every other file that shares a unity chunk with this
// one. That is not hypothetical: unordered_set.cpp declares its own local `set1_t`, and once the
// two landed in the same translation unit -Wshadow=global reported it there, against a file that
// had done nothing wrong. An anonymous namespace would not have helped, since the shadowing is of
// a *scope* rather than of a linkage.
namespace set_or_map_types {

template <typename T>
using detect_has_mapped_type = typename T::mapped_type;

using map1_t = ankerl::unordered_dense::map<int, double>;
static_assert(std::is_same_v<double, map1_t::mapped_type>);
static_assert(ankerl::unordered_dense::detail::is_detected_v<detect_has_mapped_type, map1_t>);

using map2_t = ankerl::unordered_dense::segmented_map<int, double>;
static_assert(std::is_same_v<double, map2_t::mapped_type>);
static_assert(ankerl::unordered_dense::detail::is_detected_v<detect_has_mapped_type, map2_t>);

using set1_t = ankerl::unordered_dense::set<int>;
static_assert(!ankerl::unordered_dense::detail::is_detected_v<detect_has_mapped_type, set1_t>);

using set2_t = ankerl::unordered_dense::segmented_set<int>;
static_assert(!ankerl::unordered_dense::detail::is_detected_v<detect_has_mapped_type, set2_t>);

// A segmented map is a map with a segmented_vector in the container slot, the way a realloc_map is
// one with a realloc_vector (#399): the alias and the spelled out map are one type.
namespace ud = ankerl::unordered_dense;

static_assert(
    std::is_same_v<ud::segmented_map<int, double>,
                   ud::map<int, double, ud::hash<int>, std::equal_to<int>, ud::segmented_vector<std::pair<int, double>>>>);
static_assert(
    std::is_same_v<ud::segmented_set<int>, ud::set<int, ud::hash<int>, std::equal_to<int>, ud::segmented_vector<int>>>);
static_assert(
    std::is_same_v<ud::realloc_map<int, double>,
                   ud::map<int, double, ud::hash<int>, std::equal_to<int>, ud::realloc_vector<std::pair<int, double>>>>);

// a segment size of its own, after the bucket
constexpr std::size_t small_segment = 512;
static_assert(std::is_same_v<
              ud::segmented_map<int,
                                double,
                                ud::hash<int>,
                                std::equal_to<int>,
                                std::allocator<std::pair<int, double>>,
                                ud::bucket_type::group,
                                small_segment>,
              ud::map<int,
                      double,
                      ud::hash<int>,
                      std::equal_to<int>,
                      ud::segmented_vector<std::pair<int, double>, std::allocator<std::pair<int, double>>, small_segment>>>);

// a container in the allocator slot is taken as it is
using own_segments = ud::segmented_vector<std::pair<int, double>, std::allocator<std::pair<int, double>>, small_segment>;
static_assert(std::is_same_v<ud::segmented_map<int, double, ud::hash<int>, std::equal_to<int>, own_segments>,
                             ud::map<int, double, ud::hash<int>, std::equal_to<int>, own_segments>>);

#if defined(ANKERL_UNORDERED_DENSE_PMR)
static_assert(
    std::is_same_v<ud::pmr::segmented_map<int, double>,
                   ud::map<int,
                           double,
                           ud::hash<int>,
                           std::equal_to<int>,
                           ud::segmented_vector<std::pair<int, double>,
                                                ANKERL_UNORDERED_DENSE_PMR::polymorphic_allocator<std::pair<int, double>>>>>);
static_assert(std::is_same_v<ud::pmr::segmented_set<int>,
                             ud::set<int,
                                     ud::hash<int>,
                                     std::equal_to<int>,
                                     ud::segmented_vector<int, ANKERL_UNORDERED_DENSE_PMR::polymorphic_allocator<int>>>>);
#endif

// view() needs the values in one array: there for a map and a realloc_map, not for a segmented map
template <typename T>
using detect_view = decltype(std::declval<T const&>().view());

static_assert(ud::detail::is_detected_v<detect_view, ud::map<int, double>>);
static_assert(ud::detail::is_detected_v<detect_view, ud::set<int>>);
static_assert(ud::detail::is_detected_v<detect_view, ud::realloc_map<int, double>>);
static_assert(!ud::detail::is_detected_v<detect_view, ud::segmented_map<int, double>>);
static_assert(!ud::detail::is_detected_v<detect_view, ud::segmented_set<int>>);
static_assert(!ud::detail::is_detected_v<detect_view, ud::map_view<int, double>>);

} // namespace set_or_map_types
