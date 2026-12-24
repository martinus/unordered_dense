#pragma once

#include <ankerl/unordered_dense.h>

#include <app/hashers.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>

// Types that are legal and unusual, for unit/type_matrix_*.cpp, which runs every public function on each of them. Each
// one is the kind of type that a bug was found with, or that is easy to forget while writing generic code. A new
// animal needs:
//
//   key, mapped, hash, equal            what the map is made of
//   num_keys                            how many different keys there are
//   make_key(i), make_mapped(i)         the i-th of them
//   key_id(k), mapped_id(m)             the i they were made from
//   make_other(i)    (optional)         something that converts to make_key(i) implicitly
namespace zoo {

// The control: nothing unusual.
struct plain {
    using key = int;
    using mapped = int;
    using hash = ankerl::unordered_dense::hash<int>;
    using equal = std::equal_to<int>;
    static constexpr int num_keys = 300;

    static auto make_key(int i) -> key {
        return i;
    }
    static auto make_mapped(int i) -> mapped {
        return i;
    }
    static auto key_id(key const& k) -> int {
        return k;
    }
    static auto mapped_id(mapped const& m) -> int {
        return m;
    }
};

// What most of the animals below have in common: a number, and a hash and an equality for it.
template <typename T>
struct value_hash {
    auto operator()(T const& t) const noexcept -> std::uint64_t {
        return ankerl::unordered_dense::hash<int>{}(t.value());
    }
};

template <typename T, int NumKeys = 300>
struct cage {
    using key = T;
    using mapped = T;
    using hash = value_hash<T>;
    using equal = std::equal_to<T>;
    static constexpr int num_keys = NumKeys;

    static auto make_key(int i) -> key {
        return T(i);
    }
    static auto make_mapped(int i) -> mapped {
        return T(i);
    }
    static auto key_id(key const& k) -> int {
        return k.value();
    }
    static auto mapped_id(mapped const& m) -> int {
        return m.value();
    }
};

// Two unusual things that generic code can do to a type by accident: take its address, and use a comma.
class no_address {
    int m_value = 0;

public:
    no_address() = default;
    explicit no_address(int i)
        : m_value(i) {}
    [[nodiscard]] auto value() const -> int {
        return m_value;
    }
    auto operator==(no_address const& other) const -> bool {
        return m_value == other.m_value;
    }
    void operator&() const = delete; // NOLINT(google-runtime-operator)
    template <typename T>
    void operator,(T const&) const = delete;
};

// Neither can be copied. The first is relocated by realloc_vector, the second is moved.
template <bool IsRelocatable_>
class move_only {
    std::unique_ptr<int> m_value = std::make_unique<int>(0);

public:
    using IsRelocatable = std::bool_constant<IsRelocatable_>;

    move_only() = default;
    explicit move_only(int i)
        : m_value(std::make_unique<int>(i)) {}
    [[nodiscard]] auto value() const -> int {
        return *m_value;
    }
    auto operator==(move_only const& other) const -> bool {
        return *m_value == *other.m_value;
    }
};

// Has no move operations, not even deleted ones: an rvalue is copied, and the copy may throw.
class copy_only {
    std::unique_ptr<int> m_value = std::make_unique<int>(0);

public:
    copy_only() = default;
    explicit copy_only(int i)
        : m_value(std::make_unique<int>(i)) {}
    copy_only(copy_only const& other)
        : m_value(std::make_unique<int>(*other.m_value)) {}
    auto operator=(copy_only const& other) -> copy_only& {
        *m_value = *other.m_value;
        return *this;
    }
    ~copy_only() = default;
    [[nodiscard]] auto value() const -> int {
        return *m_value;
    }
    auto operator==(copy_only const& other) const -> bool {
        return *m_value == *other.m_value;
    }
};

// Knows where it lives, as libstdc++'s std::string does: no copy of its bytes will do.
class self_pointer {
    int m_value = 0;
    int const* m_self = &m_value;

public:
    self_pointer() = default;
    explicit self_pointer(int i)
        : m_value(i) {}
    self_pointer(self_pointer const& other)
        : m_value(other.value()) {}
    auto operator=(self_pointer const& other) -> self_pointer& {
        m_value = other.value();
        return *this;
    }
    ~self_pointer() = default;
    [[nodiscard]] auto value() const -> int {
        return *m_self;
    }
    auto operator==(self_pointer const& other) const -> bool {
        return value() == other.value();
    }
};

#if defined(_MSC_VER)
#    pragma warning(push)
#    pragma warning(disable : 4324) // structure was padded due to alignment specifier
#endif
// Aligned for more than malloc promises, so realloc_vector does not take it.
class alignas(128) over_aligned {
    int m_value = 0;

public:
    over_aligned() = default;
    explicit over_aligned(int i)
        : m_value(i) {}
    [[nodiscard]] auto value() const -> int {
        return reinterpret_cast<std::uintptr_t>(this) % 128U == 0 ? m_value : -1; // NOLINT
    }
    auto operator==(over_aligned const& other) const -> bool {
        return value() == other.value();
    }
};

#if defined(_MSC_VER)
#    pragma warning(pop)
#endif

// Larger than a segment, so that one holds a single element.
class huge {
    std::array<int, 2000> m_values{};

public:
    huge() = default;
    explicit huge(int i) {
        m_values.front() = i;
        m_values.back() = i;
    }
    [[nodiscard]] auto value() const -> int {
        return m_values.front() == m_values.back() ? m_values.front() : -1;
    }
    auto operator==(huge const& other) const -> bool {
        return value() == other.value();
    }
};

// Takes everything, as std::any does, so any extra pair of parentheses or braces wraps it into itself.
class greedy {
    int m_value = 0;

public:
    greedy() = default;
    template <typename T, std::enable_if_t<!std::is_same_v<std::decay_t<T>, greedy>, bool> = true>
    greedy(T&& t) { // NOLINT(google-explicit-constructor,bugprone-forwarding-reference-overload)
        if constexpr (std::is_convertible_v<T, int>) {
            m_value = static_cast<int>(std::forward<T>(t));
        } else {
            m_value = -1;
        }
    }
    [[nodiscard]] auto value() const -> int {
        return m_value;
    }
    auto operator==(greedy const& other) const -> bool {
        return value() == other.value();
    }
};

// Functions with the names of the ones in std that generic code calls. An unqualified call finds these.
namespace adl_trap {

class prey {
    int m_value = 0;

public:
    prey() = default;
    explicit prey(int i)
        : m_value(i) {}
    [[nodiscard]] auto value() const -> int {
        return m_value;
    }
    auto operator==(prey const& other) const -> bool {
        return m_value == other.m_value;
    }
};

// clang-format off
template <typename... Args> void addressof(Args&&...) = delete;
template <typename... Args> void construct_at(Args&&...) = delete;
template <typename... Args> void destroy(Args&&...) = delete;
template <typename... Args> void destroy_at(Args&&...) = delete;
template <typename... Args> void destroy_n(Args&&...) = delete;
template <typename... Args> void distance(Args&&...) = delete;
template <typename... Args> void exchange(Args&&...) = delete;
template <typename... Args> void forward(Args&&...) = delete;
template <typename... Args> void forward_as_tuple(Args&&...) = delete;
template <typename... Args> void get_key(Args&&...) = delete;
template <typename... Args> void max(Args&&...) = delete;
template <typename... Args> void min(Args&&...) = delete;
template <typename... Args> void move(Args&&...) = delete;
template <typename... Args> void next(Args&&...) = delete;
template <typename... Args> void prefetch(Args&&...) = delete;
template <typename... Args> void uninitialized_copy(Args&&...) = delete;
template <typename... Args> void uninitialized_move(Args&&...) = delete;
// clang-format on

} // namespace adl_trap

// A hash and an equality that are templates and not transparent. They take an int as well, and hash it differently.
struct other_number {
    using key = double;
    using mapped = std::string;
    using hash = test::template_hash;
    using equal = std::equal_to<>;
    static constexpr int num_keys = 300;

    static auto make_key(int i) -> key {
        return i;
    }
    static auto make_other(int i) -> int {
        return i;
    }
    static auto make_mapped(int i) -> mapped {
        return std::to_string(i);
    }
    static auto key_id(key const& k) -> int {
        return static_cast<int>(k);
    }
    static auto mapped_id(mapped const& m) -> int {
        return std::stoi(m);
    }
};

// The key can be made from another type, which is empty after that if it was an rvalue.
struct other_pointer {
    using key = std::shared_ptr<int const>;
    using mapped = std::unique_ptr<int>;
    using hash = ankerl::unordered_dense::hash<key>;
    using equal = std::equal_to<key>;
    static constexpr int num_keys = 300;

    static auto make_other(int i) -> std::shared_ptr<int> {
        static auto const pointers = [] {
            auto all = std::array<std::shared_ptr<int>, num_keys>();
            for (std::size_t n = 0; n < all.size(); ++n) {
                all[n] = std::make_shared<int>(static_cast<int>(n));
            }
            return all;
        }();
        return pointers[static_cast<std::size_t>(i)];
    }
    static auto make_key(int i) -> key {
        return make_other(i);
    }
    static auto make_mapped(int i) -> mapped {
        return std::make_unique<int>(i);
    }
    static auto key_id(key const& k) -> int {
        return *k;
    }
    static auto mapped_id(mapped const& m) -> int {
        return *m;
    }
};

// Two keys, and a mapped type that is a proxy in a std::vector of its own.
struct two_keys {
    using key = bool;
    using mapped = bool;
    using hash = ankerl::unordered_dense::hash<bool>;
    using equal = std::equal_to<bool>;
    static constexpr int num_keys = 2;

    static auto make_key(int i) -> key {
        return i != 0;
    }
    static auto make_mapped(int i) -> mapped {
        return i % 2 != 0;
    }
    static auto key_id(key const& k) -> int {
        return k ? 1 : 0;
    }
    static auto mapped_id(mapped const& m) -> int {
        return m ? 1 : 0;
    }
};

// Hash and equality are final, have a state, cannot be default constructed, and may throw when copied.
struct odd_functions {
    using key = int;
    using mapped = std::pair<int, int>;
    static constexpr int num_keys = 300;

    class hash final {
        int m_seed;

    public:
        explicit hash(int seed)
            : m_seed(seed) {}
        hash(hash const& other) noexcept(false) = default;
        auto operator=(hash const& other) noexcept(false) -> hash& = default;
        ~hash() = default;
        auto operator()(int i) const -> std::uint32_t {
            return static_cast<std::uint32_t>(i) * 2654435761U + static_cast<std::uint32_t>(m_seed);
        }
    };

    class equal final {
        int m_state;

    public:
        explicit equal(int state)
            : m_state(state) {}
        equal(equal const& other) noexcept(false) = default;
        auto operator=(equal const& other) noexcept(false) -> equal& = default;
        ~equal() = default;
        auto operator()(int a, int b) const -> bool {
            return a + m_state == b + m_state;
        }
    };

    static auto make_key(int i) -> key {
        return i;
    }
    static auto make_mapped(int i) -> mapped {
        return {i, i};
    }
    static auto key_id(key const& k) -> int {
        return k;
    }
    static auto mapped_id(mapped const& m) -> int {
        return m.first == m.second ? m.first : -1;
    }
};

} // namespace zoo
