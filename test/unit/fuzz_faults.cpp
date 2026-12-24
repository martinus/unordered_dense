#include <ankerl/realloc_vector.h>
#include <ankerl/unordered_dense.h>

#include <app/doctest.h>
#include <fuzz/provider.h>
#include <fuzz/run.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <iterator>
#include <memory>
#include <new>
#include <type_traits>
#include <utility>
#include <vector>

// The operations of the map with a fault in the middle: the n-th allocation, hash, comparison, copy, move or
// assignment of an operation throws, the fuzzer picks n and which of them count. The tests for exception safety each
// throw at a place their author thought of; this one does not know where the interesting places are.
//
// Two maps, and what each has to hold beside it. After every operation, thrown out of or not, both maps have to
// be consistent, hold no element that was moved from, and no element may have leaked. What an operation that threw may
// have left behind is written down at that operation.
namespace {

namespace ud = ankerl::unordered_dense;

enum fault_kind : unsigned { allocating = 1U, hashing = 2U, comparing = 4U, copying = 8U, moving = 16U, assigning = 32U };

struct injected_fault : std::bad_alloc {};

struct faults {
    // NOLINTBEGIN(cppcoreguidelines-avoid-non-const-global-variables)
    static inline unsigned s_kinds = 0;
    static inline unsigned s_countdown = 0;  // 0: none
    static inline bool s_is_lasting = false; // what failed once fails again, also while the map recovers
    static inline std::size_t s_alive = 0;   // how many `tracked` there are
    // NOLINTEND(cppcoreguidelines-avoid-non-const-global-variables)

    [[nodiscard]] static auto is_due(fault_kind kind) -> bool {
        if (s_countdown == 0 || (s_kinds & kind) == 0) {
            return false;
        }
        if (s_countdown == 1 && s_is_lasting) {
            return true;
        }
        return --s_countdown == 0;
    }

    static void maybe_throw(fault_kind kind) {
        if (is_due(kind)) {
            throw injected_fault();
        }
    }
};

// Whether op threw the fault that was asked for.
template <typename Op>
[[nodiscard]] auto throws_fault(unsigned kinds, unsigned countdown, Op op) -> bool {
    faults::s_kinds = kinds;
    faults::s_countdown = countdown;
    auto threw = false;
    try {
        op();
    } catch (injected_fault const&) {
        threw = true;
    }
    faults::s_countdown = 0;
    return threw;
}

template <typename T>
struct is_debug_proxy : std::false_type {};
#if defined(_ITERATOR_DEBUG_LEVEL) && _ITERATOR_DEBUG_LEVEL != 0
// MSVC's debug containers allocate one of these in constructors that are noexcept.
template <>
struct is_debug_proxy<std::_Container_proxy> : std::true_type {};
#endif

// Does not propagate. IsEqual: all are equal; otherwise only those with the same id, and a map moves its elements one by
// one into another's memory.
template <typename T, bool IsEqual>
struct faulty_allocator {
    using value_type = T;
    using is_always_equal = std::bool_constant<IsEqual>;

    template <typename U>
    struct rebind {
        using other = faulty_allocator<U, IsEqual>;
    };

    int id = 0;

    faulty_allocator() = default;
    explicit faulty_allocator(int i)
        : id(i) {}
    template <typename U>
    faulty_allocator(faulty_allocator<U, IsEqual> const& other) noexcept // NOLINT(google-explicit-constructor)
        : id(other.id) {}

    [[nodiscard]] auto allocate(std::size_t n) -> T* {
        if constexpr (!is_debug_proxy<T>::value) {
            faults::maybe_throw(allocating);
        }
        return std::allocator<T>().allocate(n);
    }
    void deallocate(T* p, std::size_t n) noexcept {
        std::allocator<T>().deallocate(p, n);
    }

    friend auto operator==(faulty_allocator const& a, faulty_allocator const& b) noexcept -> bool {
        return IsEqual || a.id == b.id;
    }
    friend auto operator!=(faulty_allocator const& a, faulty_allocator const& b) noexcept -> bool {
        return !(a == b);
    }
};

template <typename Allocator>
[[nodiscard]] auto make_allocator(int id) -> Allocator {
    if constexpr (std::is_constructible_v<Allocator, int>) {
        return Allocator(id);
    } else { // of realloc_vector
        static_cast<void>(id);
        return Allocator();
    }
}

// Key and mapped type. Owns memory, so that ASan sees one destroyed twice or not at all, and knows when it was moved
// from. An assignment may fail before or after it has changed something. IsRelocatable, so that realloc_vector grows by
// realloc.
template <bool IsNothrow>
class tracked {
    std::unique_ptr<int> m_value;

    static void maybe_throw(fault_kind kind) noexcept(IsNothrow) {
        if constexpr (!IsNothrow) {
            faults::maybe_throw(kind);
        }
    }
    [[nodiscard]] static auto copy_of(tracked const& other) -> std::unique_ptr<int> {
        faults::maybe_throw(copying);
        return std::make_unique<int>(other.get());
    }
    [[nodiscard]] static auto take(tracked& other) noexcept(IsNothrow) -> std::unique_ptr<int> {
        maybe_throw(moving);
        return std::move(other.m_value);
    }

public:
    using IsRelocatable = std::true_type;

    explicit tracked(int value)
        : m_value(std::make_unique<int>(value)) {
        ++faults::s_alive;
    }
    tracked(tracked const& other)
        : m_value(copy_of(other)) {
        ++faults::s_alive;
    }
    tracked(tracked&& other) noexcept(IsNothrow)
        : m_value(take(other)) {
        ++faults::s_alive;
    }
    auto operator=(tracked const& other) -> tracked& {
        faults::maybe_throw(assigning);
        if (this != &other) {
            m_value = copy_of(other);
        }
        faults::maybe_throw(assigning);
        return *this;
    }
    auto operator=(tracked&& other) noexcept(IsNothrow) -> tracked& {
        maybe_throw(assigning);
        m_value = take(other);
        maybe_throw(assigning);
        return *this;
    }
    ~tracked() {
        --faults::s_alive;
    }

    [[nodiscard]] auto get() const -> int {
        REQUIRE(m_value != nullptr); // moved from
        return *m_value;
    }

    friend auto operator==(tracked const& a, tracked const& b) -> bool {
        faults::maybe_throw(comparing);
        return a.get() == b.get();
    }
};

// Four keys share each hash, so that there is something to compare.
template <bool IsNothrow>
struct faulty_hash {
    auto operator()(tracked<IsNothrow> const& key) const noexcept(IsNothrow) -> std::uint64_t {
        if constexpr (!IsNothrow) {
            faults::maybe_throw(hashing);
        }
        return ud::hash<int>{}(key.get() / 4);
    }
};

// The index grows at 52 and at 103 elements: fewer keys would never rebuild it.
constexpr auto num_keys = 160;

// What a map has to hold. An array and not a std::map, because it is copied and compared around every operation, and
// with the sanitizers on that was most of the time.
class contents {
    std::array<int, num_keys> m_values; // -1: not in it
    std::size_t m_size = 0;

    [[nodiscard]] static auto idx(int key) -> std::size_t {
        REQUIRE((key >= 0 && key < num_keys));
        return static_cast<std::size_t>(key);
    }

public:
    contents() {
        m_values.fill(-1);
    }
    [[nodiscard]] auto count(int key) const -> std::size_t {
        return m_values[idx(key)] < 0 ? 0U : 1U;
    }
    [[nodiscard]] auto at(int key) const -> int {
        REQUIRE(count(key) == 1U);
        return m_values[idx(key)];
    }
    auto try_emplace(int key, int value) -> bool {
        auto const is_new = count(key) == 0U;
        if (is_new) {
            assign(key, value);
        }
        return is_new;
    }
    void assign(int key, int value) {
        REQUIRE(value >= 0);
        m_size += 1U - count(key);
        m_values[idx(key)] = value;
    }
    void erase(int key) {
        m_size -= count(key);
        m_values[idx(key)] = -1;
    }
    [[nodiscard]] auto size() const -> std::size_t {
        return m_size;
    }
    [[nodiscard]] auto empty() const -> bool {
        return m_size == 0U;
    }
    // op(key, value) for each element
    template <typename Op>
    void each(Op op) const {
        for (int key = 0; key < num_keys; ++key) {
            if (auto const value = m_values[static_cast<std::size_t>(key)]; value >= 0) {
                op(key, value);
            }
        }
    }
    [[nodiscard]] auto holds(int key, int value) const -> bool {
        return m_values[idx(key)] == value;
    }
    friend auto operator==(contents const& a, contents const& b) -> bool {
        return a.m_values == b.m_values;
    }
};

// Every element of `some` is in a or in b.
[[nodiscard]] auto is_from(contents const& some, contents const& a, contents const& b) -> bool {
    auto result = true;
    some.each([&](int key, int value) {
        result = result && (a.holds(key, value) || b.holds(key, value));
    });
    return result;
}

[[nodiscard]] auto without(contents from, int key) -> contents {
    from.erase(key);
    return from;
}

// Reads the whole map, and requires that it is one.
template <typename Map>
[[nodiscard]] auto contents_of(Map const& map) -> contents {
    auto result = contents();
    for (auto it = map.begin(); it != map.end(); ++it) {
        REQUIRE(result.try_emplace(it->first.get(), it->second.get())); // else the key is in it twice
    }
    REQUIRE(result.size() == map.size());
    REQUIRE(map.verify(ud::verify_level::full));
    return result;
}

template <typename Map>
void do_fuzz_faults(fuzz::provider p) {
    using element = typename Map::key_type; // and mapped_type
    REQUIRE(faults::s_alive == 0);
    {
        using allocator = typename Map::allocator_type;
        auto maps = std::array<Map, 2>{Map(make_allocator<allocator>(0)), Map(make_allocator<allocator>(p.bounded(2)))};
        auto refs = std::array<contents, 2>();

        p.repeat_oneof([&] {
            // Every operation works on `map`, and some take the elements of `other`.
            auto const which = p.bounded(std::size_t{2});
            auto& map = maps[which];
            auto& other = maps[1U - which];
            auto& ref = refs[which];
            auto& other_ref = refs[1U - which];
            auto const key = p.bounded(num_keys);
            auto const arg = p.bounded(256);
            // Three in four operations get a fault, most of them an early one.
            auto const countdown = p.integral<bool>() ? p.bounded(4U) : p.bounded(256U);
            auto const kinds = p.bounded(64U);
            faults::s_is_lasting = p.integral<bool>();
            auto faulty = [&](auto op) {
                return throws_fault(kinds, countdown, op);
            };

            auto const before = ref;
            auto const other_before = other_ref;
            auto threw = false;
            // For what is left behind when an operation throws and is allowed to change something.
            auto resync = [&] {
                ref = contents_of(map);
                other_ref = contents_of(other);
            };

            switch (p.bounded(22)) {
            case 0:
                threw = faulty([&] {
                    map.try_emplace(element(key), arg);
                });
                if (!threw) {
                    ref.try_emplace(key, arg);
                }
                break;
            case 1:
                threw = faulty([&] {
                    map.emplace(element(key), element(arg));
                });
                if (!threw) {
                    ref.try_emplace(key, arg);
                }
                break;
            case 2: // the element is made first, to see its key
                threw = faulty([&] {
                    map.emplace(key, arg);
                });
                if (!threw) {
                    ref.try_emplace(key, arg);
                }
                break;
            case 20:
                threw = faulty([&] {
                    map.insert_or_assign(element(key), element(arg));
                });
                if (threw) { // the assignment may have happened
                    ref = contents_of(map);
                    REQUIRE((ref == before ||
                             (before.count(key) != 0 && without(ref, key) == without(before, key) && ref.at(key) == arg)));
                } else {
                    ref.assign(key, arg);
                }
                break;
            case 3: // one after the other, so the ones before the fault are in
                threw = faulty([&] {
                    for (int i = 0; i < arg; ++i) {
                        map.try_emplace(element((key + i) % num_keys), arg);
                    }
                });
                for (int i = 0; i < arg && (!threw || ref.size() < map.size()); ++i) {
                    ref.try_emplace((key + i) % num_keys, arg);
                }
                break;
            case 4:
            case 5: {
                auto const is_extract = p.integral<bool>();
                threw = faulty([&] {
                    if (is_extract) {
                        static_cast<void>(map.extract(element(key)));
                    } else {
                        map.erase(element(key));
                    }
                });
                if (threw) {
                    // The last element fills the hole. If it cannot, the map is as it was, without the element, or empty.
                    ref = contents_of(map);
                    REQUIRE((ref == before || ref == without(before, key) || ref.empty()));
                } else {
                    ref.erase(key);
                }
                break;
            }
            case 6: { // which elements go depends on their order
                auto const from = map.empty() ? 0U : static_cast<std::size_t>(key) % map.size();
                auto const to = map.empty() ? 0U : from + (static_cast<std::size_t>(arg) % (map.size() - from + 1U));
                threw = faulty([&] {
                    map.erase(map.cbegin() + static_cast<std::ptrdiff_t>(from),
                              map.cbegin() + static_cast<std::ptrdiff_t>(to));
                });
                ref = contents_of(map);
                REQUIRE(is_from(ref, before, before));
                REQUIRE((threw || ref.size() == before.size() - (to - from)));
                break;
            }
            case 7:
                threw = faulty([&] {
                    std::erase_if(map, [&](auto const& kv) {
                        return kv.second.get() % 3 == arg % 3;
                    });
                });
                ref = contents_of(map);
                REQUIRE(is_from(ref, before, before));
                before.each([&](int k, int v) {
                    REQUIRE((threw || (v % 3 == arg % 3) == (ref.count(k) == 0)));
                });
                break;
            case 8:
                threw = faulty([&] {
                    map.clear();
                });
                REQUIRE(!threw);
                ref = contents();
                break;
            case 9: // hashes the keys to find their slots, if the index is large enough for that to be worth it
                if (map.size() < 32U) {
                    map.reserve(4096);
                }
                threw = faulty([&] {
                    map.clear(ud::clear_mode::sparse);
                });
                ref = contents_of(map);
                REQUIRE(ref.empty()); // also when it threw
                break;
            case 10:
                threw = faulty([&] {
                    map.reserve(static_cast<std::size_t>(arg));
                });
                break;
            case 11:
                threw = faulty([&] {
                    map.rehash(static_cast<std::size_t>(arg));
                });
                break;
            case 12:
                threw = faulty([&] {
                    auto const copy = Map(map);
                    REQUIRE(copy.size() == map.size());
                });
                break;
            case 13:
                threw = faulty([&] {
                    other = map;
                });
                if (threw) {
                    resync();
                    REQUIRE(ref == before);
                    REQUIRE(is_from(other_ref, before, other_before));
                } else {
                    other_ref = ref;
                }
                break;
            case 14: // moved from: valid, not specified
                threw = faulty([&] {
                    other = std::move(map);
                });
                resync(); // NOLINT(bugprone-use-after-move,hicpp-invalid-access-moved)
                REQUIRE((threw || other_ref == before));
                REQUIRE(is_from(other_ref, before, other_before));
                REQUIRE(is_from(ref, before, other_before));
                break;
            case 15:
                threw = faulty([&] {
                    map.merge(other);
                });
                if (threw) {
                    // The element on its way may be lost. If `other` cannot be indexed again, it is empty.
                    resync();
                    REQUIRE(is_from(ref, before, other_before));
                    REQUIRE(is_from(other_ref, other_before, other_before));
                    REQUIRE(is_from(before, ref, ref));
                    auto num_lost = 0;
                    other_before.each([&](int k, int /*v*/) {
                        num_lost += ref.count(k) + other_ref.count(k) == 0 ? 1 : 0;
                    });
                    REQUIRE((num_lost <= 1 || other_ref.empty()));
                } else {
                    auto rest = contents();
                    other_ref.each([&](int k, int v) {
                        if (!ref.try_emplace(k, v)) {
                            rest.assign(k, v);
                        }
                    });
                    other_ref = rest;
                }
                break;
            case 16:
                threw = faulty([&] {
                    map.insert(other.begin(), other.end());
                });
                if (threw) {
                    ref = contents_of(map);
                    REQUIRE(is_from(ref, before, other_before));
                    REQUIRE(is_from(before, ref, ref));
                } else {
                    other_ref.each([&](int k, int v) {
                        ref.try_emplace(k, v);
                    });
                }
                break;
            case 17: {
                auto it = map.find(element(key));
                if (it == map.end()) {
                    break;
                }
                auto const new_key = arg % num_keys;
                threw = faulty([&] {
                    map.replace_key(it, element(new_key));
                });
                if (threw) {
                    // Empty: a key that can be neither moved nor assigned without a throw.
                    ref = contents_of(map);
                    REQUIRE((ref == before || ref == without(before, key) || ref.empty()));
                } else if (ref.count(new_key) == 0) {
                    ref.assign(new_key, ref.at(key));
                    ref.erase(key);
                }
                break;
            }
            case 18: { // each of them twice
                auto values = typename Map::value_container_type(make_allocator<allocator>(p.bounded(2)));
                for (auto const& kv : other) {
                    values.emplace_back(kv);
                    values.emplace_back(kv);
                }
                threw = faulty([&] {
                    map.replace(std::move(values));
                });
                if (threw) {
                    ref = contents_of(map);
                    REQUIRE((ref == before || ref.empty()));
                } else {
                    ref = other_ref;
                }
                break;
            }
            case 19:
                if (map.get_allocator() == other.get_allocator()) {
                    map.swap(other);
                    std::swap(ref, other_ref);
                }
                break;
            default: {
                auto keys = std::vector<element>();
                auto num_present = std::size_t();
                for (int i = 0; i < 40; ++i) {
                    keys.emplace_back((key + i) % num_keys);
                    num_present += ref.count((key + i) % num_keys);
                }
                auto num_visited = std::size_t();
                threw = faulty([&] {
                    map.visit(keys.begin(), keys.end(), [&](auto const& kv) {
                        REQUIRE(kv.first.get() < num_keys);
                        ++num_visited;
                    });
                });
                REQUIRE((threw || num_visited == num_present));
                break;
            }
            }

            REQUIRE(contents_of(map) == ref);
            REQUIRE(contents_of(other) == other_ref);
            REQUIRE(faults::s_alive == 2U * (ref.size() + other_ref.size()));
        });
    }
    REQUIRE(faults::s_alive == 0);
}

template <bool IsNothrow, typename Values>
using faulty_map = ud::map<tracked<IsNothrow>, tracked<IsNothrow>, faulty_hash<IsNothrow>, std::equal_to<>, Values>;

template <bool IsNothrow>
using faulty_segmented_map = ud::segmented_map<tracked<IsNothrow>,
                                               tracked<IsNothrow>,
                                               faulty_hash<IsNothrow>,
                                               std::equal_to<>,
                                               faulty_allocator<std::pair<tracked<IsNothrow>, tracked<IsNothrow>>, IsNothrow>>;

template <bool IsNothrow>
void pick_map(fuzz::provider p) {
    using value_type = std::pair<tracked<IsNothrow>, tracked<IsNothrow>>;
    switch (p.bounded(3)) {
    case 0:
        do_fuzz_faults<faulty_map<IsNothrow, faulty_allocator<value_type, IsNothrow>>>(p.copy());
        break;
    case 1:
        do_fuzz_faults<faulty_segmented_map<IsNothrow>>(p.copy());
        break;
    default:
        do_fuzz_faults<faulty_map<IsNothrow, ud::realloc_vector<value_type>>>(p.copy());
        break;
    }
}

} // namespace

FUZZ_TEST_CASE(fuzz_faults, p) {
    if (p.integral<bool>()) {
        pick_map<true>(p.copy());
    } else {
        pick_map<false>(p.copy());
    }
}
