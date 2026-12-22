///////////////////////// ankerl::unordered_dense::small_map /////////////////////////

// A map and a set that keep their first N elements inside the object: no allocation and no hashing until they outgrow it.
// Version 5.4.0
// https://github.com/martinus/unordered_dense
//
// Licensed under the MIT License <http://opensource.org/licenses/MIT>.
// SPDX-License-Identifier: MIT
// Copyright (c) 2022 Martin Leitner-Ankerl <martin.ankerl@gmail.com>
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all
// copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.

// The guard is named after the library, not after the file's path as llvm-header-guard wants.
#ifndef ANKERL_UNORDERED_DENSE_SMALL_MAP_H // NOLINT(llvm-header-guard)
#define ANKERL_UNORDERED_DENSE_SMALL_MAP_H

#include "unordered_dense.h" // for map, set, hash, the version namespace and the error functions

#include <array>            // for array
#include <cstddef>          // for size_t, ptrdiff_t
#include <cstdint>          // for uint8_t, uint32_t, uint64_t
#include <cstring>          // for memcpy, memset
#include <functional>       // for equal_to
#include <initializer_list> // for initializer_list
#include <memory>           // for allocator, allocator_traits, addressof
#include <new>              // for launder, operator new
#include <tuple>            // for forward_as_tuple
#include <type_traits>      // for conditional_t, enable_if_t, bool_constant
#include <utility>          // for as_const, exchange, forward, move, move_if_noexcept, pair, piecewise_construct

// MSVC gives a class with several empty bases a byte for each but the first unless told otherwise.
#if defined(_MSC_VER)
#    define ANKERL_UNORDERED_DENSE_EMPTY_BASES __declspec(empty_bases) // NOLINT(cppcoreguidelines-macro-usage)
#else
#    define ANKERL_UNORDERED_DENSE_EMPTY_BASES
#endif

namespace ankerl::unordered_dense {
inline namespace ANKERL_UNORDERED_DENSE_NAMESPACE {
namespace detail {

// Holds the hash, the key_equal or the allocator, and takes no space if it is empty and not final.
template <class T, int Tag, bool = std::is_empty_v<T> && !std::is_final_v<T>>
class ebo : private T {
public:
    ebo() = default;
    explicit ebo(T t)
        : T(std::move(t)) {}
    [[nodiscard]] auto get() -> T& {
        return *this;
    }
    [[nodiscard]] auto get() const -> T const& {
        return *this;
    }
};

template <class T, int Tag>
class ebo<T, Tag, false> {
    T m_value{};

public:
    ebo() = default;
    explicit ebo(T t)
        : m_value(std::move(t)) {}
    [[nodiscard]] auto get() -> T& {
        return m_value;
    }
    [[nodiscard]] auto get() const -> T const& {
        return m_value;
    }
};

// The T that was constructed in this storage. Byte is unsigned char, const if T is.
template <class T, class Byte>
[[nodiscard]] auto object_in(Byte* storage) noexcept -> T* {
    auto* p = reinterpret_cast<T*>(storage); // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
#if defined(__cpp_lib_launder)
    return std::launder(p);
#else
    return p; // clang 5 with its own library
#endif
}

// Sixteen one-byte fingerprints compared at once: bit i of the result is set if p[i] == wanted.
[[nodiscard]] inline auto match_sixteen(std::uint8_t const* p, std::uint8_t wanted) -> std::uint32_t {
#if ANKERL_UNORDERED_DENSE_HAS_SSE2
    // NOLINTBEGIN(portability-simd-intrinsics)
    auto const lanes = _mm_loadu_si128(reinterpret_cast<__m128i const*>(p)); // NOLINT
    return static_cast<std::uint32_t>(_mm_movemask_epi8(_mm_cmpeq_epi8(lanes, _mm_set1_epi8(static_cast<char>(wanted)))));
    // NOLINTEND(portability-simd-intrinsics)
#else
    auto bits = std::uint32_t{};
    for (unsigned i = 0; i < 16; ++i) {
        bits |= static_cast<std::uint32_t>(p[i] == wanted) << i;
    }
    return bits;
#endif
}

// Three states, each with its elements contiguous and in the same order as in map and set: insertion
// order, and an erase moves the last element into the hole.
//
// Inline: up to N elements in m_storage. A lookup compares the key with each of them; nothing is
// allocated and the hash is never called.
//
// Block: up to max_block_size elements in one allocation, each with a byte of its hash in front of
// them. A lookup compares all those bytes at once and then the keys that match, so there is no index:
// where the byte is says where the element is.
//
// Large: m_storage holds an ordinary map or set that owns all elements.
//
// It only ever goes down this list, when an insert or reserve() needs the room. erase() and clear()
// never go back, so that a size that hovers around a limit does not switch over and over. Only a
// moved-from object is inline again, and one that gets at most N elements from a block it cannot
// take over: by a copy, or a move between unequal allocators.
//
// Moving or swapping an inline object moves its elements, so unlike for map it invalidates
// iterators, pointers and references.
#if defined(_MSC_VER)
#    pragma warning(push)
#    pragma warning(disable : 4324) // padded because of alignas, which is the point of it
#endif
template <class Key, class T, std::size_t N, class Hash, class KeyEqual, class Allocator>
class ANKERL_UNORDERED_DENSE_EMPTY_BASES small_table
    : public std::conditional_t<is_map_v<T>, base_table_type_map<T>, base_table_type_set>, // mapped_type
      private ebo<Hash, 0>,
      private ebo<KeyEqual, 1>,
      private ebo<Allocator, 2> {
    static_assert(N >= 1, "use map or set for a table without inline elements");

public:
    using large_type = table<Key, T, Hash, KeyEqual, Allocator, bucket_type::group>;
    using key_type = Key;
    using value_type = typename large_type::value_type;
    using size_type = std::size_t;
    using difference_type = std::ptrdiff_t;
    using hasher = Hash;
    using key_equal = KeyEqual;
    using allocator_type = Allocator;
    using reference = value_type&;
    using const_reference = value_type const&;
    using pointer = value_type*;
    using const_pointer = value_type const*;
    using const_iterator = value_type const*;
    using iterator = std::conditional_t<is_map_v<T>, value_type*, const_iterator>;

    static constexpr std::size_t inline_capacity = N;

private:
    using alloc_traits = std::allocator_traits<Allocator>;
    static_assert(std::is_same_v<typename alloc_traits::value_type, value_type>, "the allocator has to be for value_type");

    static constexpr std::size_t storage_size = sizeof(value_type) * N > sizeof(large_type) ? sizeof(value_type) * N
                                                                                            : sizeof(large_type);
    static constexpr std::size_t storage_align = alignof(value_type) > alignof(large_type) ? alignof(value_type)
                                                                                           : alignof(large_type);

    // m_state: one of these two, or the capacity of the block
    static constexpr std::uint32_t state_inline = 0;
    static constexpr std::uint32_t state_large = 1;

    static constexpr std::size_t max_block_size = 32;
    // The fingerprints sit in front of the elements, in as many elements' worth of memory as they need.
    static constexpr std::size_t block_header = (max_block_size + sizeof(value_type) - 1) / sizeof(value_type);
    using block_pointer = typename alloc_traits::pointer;
    static_assert(sizeof(block_pointer) <= storage_size && alignof(block_pointer) <= storage_align);
    static constexpr bool nothrow_move = std::is_nothrow_move_constructible_v<value_type> &&
                                         std::is_nothrow_move_constructible_v<Hash> &&
                                         std::is_nothrow_move_constructible_v<KeyEqual>;
    static constexpr bool nothrow_assign =
        nothrow_move && std::is_nothrow_move_assignable_v<Hash> && std::is_nothrow_move_assignable_v<KeyEqual>;
    // Whether the arguments are the value, so that the key can be looked up before anything is made.
    // Not for an array or a function: that is a key of type pointer only after a conversion.
    template <class... Args>
    static constexpr bool emplace_key_first_v =
        !(... || (std::is_array_v<std::remove_reference_t<Args>> || std::is_function_v<std::remove_reference_t<Args>>)) &&
        (is_one<value_type, Args...>::value || (is_map_v<T> && is_key_and_mapped<Key, T, Args...>::value));

    // so that a capacity of 0 and {} are not taken for a range
    template <class It>
    using if_iterator = decltype(*std::declval<It&>());

    alignas(storage_align) std::array<unsigned char, storage_size> m_storage;
    std::uint32_t m_count = 0; // number of elements; not used by a large table
    std::uint32_t m_state = state_inline;

    [[nodiscard]] auto hash_ref() const -> Hash const& {
        return static_cast<ebo<Hash, 0> const&>(*this).get();
    }
    [[nodiscard]] auto equal_ref() const -> KeyEqual const& {
        return static_cast<ebo<KeyEqual, 1> const&>(*this).get();
    }
    [[nodiscard]] auto alloc_ref() -> Allocator& {
        return static_cast<ebo<Allocator, 2>&>(*this).get();
    }
    [[nodiscard]] auto alloc_ref() const -> Allocator const& {
        return static_cast<ebo<Allocator, 2> const&>(*this).get();
    }

    [[nodiscard]] auto is_large() const noexcept -> bool {
        return m_state == state_large;
    }
    [[nodiscard]] auto is_inline() const noexcept -> bool {
        return m_state == state_inline;
    }
    [[nodiscard]] auto is_block() const noexcept -> bool {
        return m_state > state_large;
    }
    // Not for a large table.
    [[nodiscard]] auto capacity() const noexcept -> std::size_t {
        return is_block() ? m_state : N;
    }
    [[nodiscard]] auto large() noexcept -> large_type& {
        return *object_in<large_type>(m_storage.data());
    }
    [[nodiscard]] auto large() const noexcept -> large_type const& {
        return *object_in<large_type const>(m_storage.data());
    }
    [[nodiscard]] auto inline_data() noexcept -> value_type* {
        return object_in<value_type>(m_storage.data());
    }
    [[nodiscard]] auto inline_data() const noexcept -> value_type const* {
        return object_in<value_type const>(m_storage.data());
    }
    [[nodiscard]] auto block() const noexcept -> block_pointer const& {
        return *object_in<block_pointer const>(m_storage.data());
    }
    [[nodiscard]] static auto block_values(block_pointer const& p) noexcept -> value_type* {
        return std::addressof(*p) + block_header;
    }
    [[nodiscard]] static auto block_fingerprints(block_pointer const& p) noexcept -> std::uint8_t* {
        return reinterpret_cast<std::uint8_t*>(std::addressof(*p)); // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
    }
    // Not for a large table.
    [[nodiscard]] auto small_data() const noexcept -> value_type* {
        return is_block() ? block_values(block())
                          : const_cast<value_type*>(inline_data()); // NOLINT(cppcoreguidelines-pro-type-const-cast)
    }
    [[nodiscard]] auto mutable_data() noexcept -> value_type* {
        return const_cast<value_type*>(std::as_const(*this).data()); // NOLINT(cppcoreguidelines-pro-type-const-cast)
    }

    // The low byte of the hash, as in the large table's groups: a hash that is not
    // avalanching goes through this library's own first. Never 0, which marks an unused slot.
    template <class K>
    [[nodiscard]] auto fingerprint(K const& key) const -> std::uint8_t {
        auto mixed = static_cast<std::uint64_t>(hash_ref()(key));
        if constexpr (!hash_is_avalanching_v<Hash>) {
            mixed = hash_int(mixed);
        }
        auto const byte = static_cast<std::uint8_t>(mixed & 0xFFU);
        return byte == 0 ? std::uint8_t{8} : byte;
    }

    // Capacities double as a vector's do, from at least 8 up to max_block_size.
    [[nodiscard]] static constexpr auto block_capacity_for(std::size_t count) -> std::uint32_t {
        auto capacity = std::uint32_t{8};
        while (capacity < count) {
            capacity *= 2;
        }
        return capacity;
    }

    // A block under construction, freed with what is in it unless adopt() takes it.
    // NOLINTBEGIN(misc-non-private-member-variables-in-classes)
    struct new_block {
        small_table& owner;
        std::uint32_t capacity;
        block_pointer pointer;
        value_type* values;
        std::size_t first = 0; // the elements [first, last) are constructed
        std::size_t last = 0;
        bool done = false;

        new_block(small_table& table, std::uint32_t cap)
            : owner(table)
            , capacity(cap)
            , pointer(alloc_traits::allocate(table.alloc_ref(), block_header + cap))
            , values(block_values(pointer)) {
            // all of them, since a lookup reads sixteen whatever the count is
            std::memset(block_fingerprints(pointer), 0, max_block_size);
        }
        new_block(new_block const&) = delete;
        new_block(new_block&&) = delete;
        auto operator=(new_block const&) -> new_block& = delete;
        auto operator=(new_block&&) -> new_block& = delete;
        ~new_block() {
            if (!done) {
                for (; first != last; ++first) {
                    alloc_traits::destroy(owner.alloc_ref(), values + first);
                }
                alloc_traits::deallocate(owner.alloc_ref(), pointer, block_header + capacity);
            }
        }
    };
    // NOLINTEND(misc-non-private-member-variables-in-classes)

    // *this is small and its elements have moved out of, or are not in, the memory it holds.
    void adopt(new_block& fresh, std::uint32_t count) noexcept {
        free_block();
        ::new (static_cast<void*>(m_storage.data())) block_pointer(fresh.pointer);
        m_state = fresh.capacity;
        m_count = count;
        fresh.done = true;
    }

    // Block only: the pointer to it, which *this no longer holds.
    [[nodiscard]] auto release_block() noexcept -> block_pointer {
        auto p = block();
        object_in<block_pointer>(m_storage.data())->~block_pointer(); // an allocator's pointer can be a class
        return p;
    }

    void free_block() noexcept {
        if (is_block()) {
            alloc_traits::deallocate(alloc_ref(), release_block(), block_header + m_state);
        }
    }

    void fill_fingerprints(std::uint8_t* to) const {
        if (is_block()) {
            std::memcpy(to, block_fingerprints(block()), max_block_size);
        } else {
            for (std::size_t i = 0; i < m_count; ++i) {
                to[i] = fingerprint(get_key(inline_data()[i]));
            }
        }
    }

    // Small only: into a block with room for capacity elements, with one more element made from args
    // at the end if there are any. That one is made first, since args may refer to an element. If
    // anything throws, *this is unchanged, except by a throwing move of a type that has no copy.
    template <class... Args>
    void move_to_block(std::uint32_t capacity, [[maybe_unused]] std::uint8_t new_fingerprint, Args&&... args) {
        auto fresh = new_block(*this, capacity);
        auto* fingerprints = block_fingerprints(fresh.pointer);
        fill_fingerprints(fingerprints);
        auto count = m_count;
        if constexpr (sizeof...(Args) != 0) {
            alloc_traits::construct(alloc_ref(), fresh.values + count, std::forward<Args>(args)...);
            fingerprints[count] = new_fingerprint;
            ++count;
        }
        // from the back, so that what is constructed is one range
        fresh.first = m_count;
        fresh.last = count;
        auto* values = small_data();
        while (fresh.first != 0) {
            alloc_traits::construct(
                alloc_ref(), fresh.values + (fresh.first - 1), std::move_if_noexcept(values[fresh.first - 1]));
            --fresh.first;
        }
        destroy_elements(small_data());
        adopt(fresh, count);
    }

    [[nodiscard]] static auto get_key(value_type const& value) -> key_type const& {
        if constexpr (is_map_v<T>) {
            return value.first;
        } else {
            return value;
        }
    }

    template <class LargeIt>
    [[nodiscard]] auto from_large(LargeIt it) -> value_type* {
        return mutable_data() + (it - large().begin());
    }

    // Small only. Leaves the memory of a block.
    void destroy_elements([[maybe_unused]] value_type* values) noexcept {
        // any other allocator may count what it destroys
        if constexpr (!std::is_trivially_destructible_v<value_type> ||
                      !std::is_same_v<Allocator, std::allocator<value_type>>) {
            for (std::size_t i = 0; i < m_count; ++i) {
                alloc_traits::destroy(alloc_ref(), values + i);
            }
        }
        m_count = 0;
    }

    // Leaves an empty inline table behind.
    void destroy_all() noexcept {
        if (is_inline()) {
            destroy_elements(inline_data());
        } else {
            destroy_heap();
        }
    }
    ANKERL_UNORDERED_DENSE_NOINLINE void destroy_heap() noexcept {
        if (is_large()) {
            large().~large_type();
        } else {
            destroy_elements(block_values(block()));
            free_block();
        }
        m_state = state_inline;
        m_count = 0;
    }

    // Empties the table it points to when it goes, if any.
    class emptier {
        small_table* m_table;

    public:
        explicit emptier(small_table* table)
            : m_table(table) {}
        emptier(emptier const&) = delete;
        emptier(emptier&&) = delete;
        auto operator=(emptier const&) -> emptier& = delete;
        auto operator=(emptier&&) -> emptier& = delete;
        ~emptier() {
            if (m_table != nullptr) {
                m_table->destroy_all();
            }
        }
        void set(small_table* table) {
            m_table = table;
        }
    };

    // Constructs other's elements at to, and counts them in constructed as it goes. They are copied if
    // other is const and moved if not; if a move throws, other is emptied, as some have moved already.
    template <class Source, class Count>
    void construct_elements(value_type* to, Source& other, Count& constructed) {
        constexpr auto is_copy = std::is_const_v<Source>;
        using from_t = std::conditional_t<is_copy, value_type const&, value_type&&>;
        auto* from = other.small_data();
        auto on_throw = emptier(nullptr);
        if constexpr (!is_copy) {
            on_throw.set(&other);
        }
        auto const n = std::size_t{other.m_count}; // read once
        for (std::size_t i = 0; i < n; ++i) {
            alloc_traits::construct(alloc_ref(), to + i, static_cast<from_t>(from[i]));
            ++constructed;
        }
        on_throw.set(nullptr);
    }

    // The same for all elements of a block, into *this, which is inline and empty. As many as fit go
    // inline.
    template <class Source>
    void construct_from_block(Source& other) {
        if (other.m_count <= N) { // always, if N is so large that there are no blocks
            construct_elements(inline_data(), other, m_count);
            return;
        }
        auto fresh = new_block(*this, block_capacity_for(other.m_count));
        other.fill_fingerprints(block_fingerprints(fresh.pointer));
        construct_elements(fresh.values, other, fresh.last);
        adopt(fresh, other.m_count);
    }

    // Takes other's elements and leaves it empty; *this is inline and empty, and holds the allocator to
    // use. If memory runs out other is unchanged, and if moving an element throws other is empty.
    void take_elements(small_table& other) {
        if (other.is_inline()) {
            construct_elements(inline_data(), other, m_count);
            other.destroy_elements(other.inline_data());
            return;
        }
        if (other.is_block() && alloc_ref() == other.alloc_ref()) {
            ::new (static_cast<void*>(m_storage.data())) block_pointer(other.release_block());
            m_state = std::exchange(other.m_state, state_inline);
            m_count = std::exchange(other.m_count, 0U);
            return;
        }
        if (other.is_large()) {
            ::new (static_cast<void*>(m_storage.data())) large_type(std::move(other.large()), alloc_ref());
            m_state = state_large;
        } else {
            construct_from_block(other);
        }
        other.destroy_heap();
    }

    void copy_elements(small_table const& other) {
        if (other.is_inline()) {
            construct_elements(inline_data(), other, m_count);
        } else if (other.is_large()) {
            ::new (static_cast<void*>(m_storage.data())) large_type(other.large(), alloc_ref());
            m_state = state_large;
        } else {
            construct_from_block(other);
        }
    }

    // An element that is not in the table yet, made with the table's allocator.
    class new_value {
        small_table& m_owner;
        alignas(value_type) std::array<unsigned char, sizeof(value_type)> m_bytes;

    public:
        template <class... Args>
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-member-init,hicpp-member-init)
        explicit new_value(small_table& owner, Args&&... args)
            : m_owner(owner) {
            alloc_traits::construct(
                owner.alloc_ref(), reinterpret_cast<value_type*>(m_bytes.data()), std::forward<Args>(args)...); // NOLINT
        }
        new_value(new_value const&) = delete;
        new_value(new_value&&) = delete;
        auto operator=(new_value const&) -> new_value& = delete;
        auto operator=(new_value&&) -> new_value& = delete;
        ~new_value() {
            alloc_traits::destroy(m_owner.alloc_ref(), std::addressof(get()));
        }
        [[nodiscard]] auto get() -> value_type& {
            return *object_in<value_type>(m_bytes.data());
        }
    };

    // Moves elements back out of a large table that could not be completed.
    // NOLINTBEGIN(misc-non-private-member-variables-in-classes)
    struct undo_moves {
        small_table& owner;
        large_type& grown;
        value_type* values;
        bool active = std::is_nothrow_move_constructible_v<value_type>;

        undo_moves(small_table& table, large_type& to, value_type* from)
            : owner(table)
            , grown(to)
            , values(from) {}
        undo_moves(undo_moves const&) = delete;
        undo_moves(undo_moves&&) = delete;
        auto operator=(undo_moves const&) -> undo_moves& = delete;
        auto operator=(undo_moves&&) -> undo_moves& = delete;
        ~undo_moves() {
            if (active) {
                // const_cast: a set hands out its elements as const
                auto* from = const_cast<value_type*>(grown.values().data()); // NOLINT(cppcoreguidelines-pro-type-const-cast)
                for (std::size_t i = 0; i < grown.size(); ++i) {
                    alloc_traits::destroy(owner.alloc_ref(), values + i);
                    alloc_traits::construct(owner.alloc_ref(), values + i, std::move(from[i]));
                }
            }
        }
    };
    // NOLINTEND(misc-non-private-member-variables-in-classes)

    // The switch from small to large, with room for capacity elements. If an allocation, the hash, the
    // key_equal or a copy throws, *this is unchanged.
    void make_large(std::size_t capacity) {
        auto grown = large_type(0, hash_ref(), equal_ref(), alloc_ref());
        grown.reserve(capacity);
        auto* values = small_data();
        auto undo = undo_moves(*this, grown, values);
        for (std::size_t i = 0; i < m_count; ++i) {
            grown.insert(std::move_if_noexcept(values[i]));
        }
        undo.active = false;
        destroy_all();
        ::new (static_cast<void*>(m_storage.data())) large_type(std::move(grown));
        m_state = state_large;
    }

    // The element with this key, or one past the last.
    template <class K>
    [[nodiscard]] auto find_inline(K const& key) const -> value_type const* {
        auto const* it = inline_data();
        auto const* last = it + m_count;
        while (it != last && !equal_ref()(key, get_key(*it))) {
            ++it;
        }
        return it;
    }
    // nullptr on a miss: the end of the block is only computed by callers that need it.
    template <class K>
    [[nodiscard]] auto find_block(K const& key, std::uint8_t wanted) const -> value_type const* {
        auto const* fingerprints = block_fingerprints(block());
        // unused fingerprints are 0, which no fingerprint is
        auto matches = match_sixteen(fingerprints, wanted) | (match_sixteen(fingerprints + 16, wanted) << 16U);
        auto const* values = block_values(block());
        for (; matches != 0; matches &= matches - 1U) {
            auto const* it = values + countr_zero(matches);
            if (ANKERL_UNORDERED_DENSE_LIKELY(equal_ref()(key, get_key(*it)))) {
                return it;
            }
        }
        return nullptr;
    }

    template <class K>
    [[nodiscard]] auto do_find(K const& key) const -> value_type const* {
        if (ANKERL_UNORDERED_DENSE_LIKELY(is_inline())) {
            return find_inline(key);
        }
        if (is_block()) {
            auto const* it = find_block(key, fingerprint(key));
            return it != nullptr ? it : block_values(block()) + m_count;
        }
        return large().values().data() + (large().find(key) - large().begin());
    }

    template <class K>
    [[nodiscard]] auto do_contains(K const& key) const -> bool {
        if (is_inline()) {
            return find_inline(key) != inline_data() + m_count;
        }
        return is_large() ? large().contains(key) : find_block(key, fingerprint(key)) != nullptr;
    }

    template <class K>
    [[nodiscard]] auto do_find_mutable(K const& key) -> value_type* {
        return const_cast<value_type*>(do_find(key)); // NOLINT(cppcoreguidelines-pro-type-const-cast)
    }

    // Finds the key, or constructs an element from args. This much is worth having in the caller.
    template <class K, class... Args>
    auto find_or_append(K const& key, Args&&... args) -> std::pair<iterator, bool> {
        if (is_inline()) {
            auto* it = const_cast<value_type*>(find_inline(key)); // NOLINT(cppcoreguidelines-pro-type-const-cast)
            if (it != inline_data() + m_count) {
                return {it, false};
            }
            if (m_count != N) {
                alloc_traits::construct(alloc_ref(), it, std::forward<Args>(args)...);
                ++m_count;
                return {it, true};
            }
            return {grow_and_append(N < max_block_size ? fingerprint(key) : std::uint8_t{}, std::forward<Args>(args)...),
                    true};
        }
        return find_or_append_block(key, std::forward<Args>(args)...);
    }

    template <class K, class... Args>
    ANKERL_UNORDERED_DENSE_NOINLINE auto find_or_append_block(K const& key, Args&&... args) -> std::pair<iterator, bool> {
        auto const wanted = fingerprint(key);
        auto* it = const_cast<value_type*>(find_block(key, wanted)); // NOLINT(cppcoreguidelines-pro-type-const-cast)
        if (it != nullptr) {
            return {it, false};
        }
        if (m_count == m_state) {
            return {grow_and_append(wanted, std::forward<Args>(args)...), true};
        }
        auto* end = block_values(block()) + m_count;
        alloc_traits::construct(alloc_ref(), end, std::forward<Args>(args)...);
        block_fingerprints(block())[m_count] = wanted;
        ++m_count;
        return {end, true};
    }

    // Small and full.
    template <class... Args>
    ANKERL_UNORDERED_DENSE_NOINLINE auto grow_and_append([[maybe_unused]] std::uint8_t new_fingerprint, Args&&... args)
        -> value_type* {
        if constexpr (N < max_block_size) {
            if (m_count != max_block_size) {
                move_to_block(block_capacity_for(std::size_t{m_count} + 1), new_fingerprint, std::forward<Args>(args)...);
                return block_values(block()) + (m_count - 1);
            }
        }
        // args may refer to an element, so the new one is made before they move out
        auto value = new_value(*this, std::forward<Args>(args)...);
        make_large(std::size_t{m_count} * 2);
        return from_large(large().insert(std::move(value.get())).first);
    }

    template <class K, class... Args>
    auto do_try_emplace(K&& key, Args&&... args) -> std::pair<iterator, bool> {
        if (is_large()) {
            auto r = large().try_emplace(std::forward<K>(key), std::forward<Args>(args)...);
            return {from_large(r.first), r.second};
        }
        return find_or_append(key,
                              std::piecewise_construct,
                              std::forward_as_tuple(std::forward<K>(key)),
                              std::forward_as_tuple(std::forward<Args>(args)...));
    }

    // args are the value, or the key and the mapped value; key is the key in them.
    template <class... Args>
    auto do_emplace(Key const& key, Args&&... args) -> std::pair<iterator, bool> {
        if (is_large()) {
            auto r = large().emplace(std::forward<Args>(args)...);
            return {from_large(r.first), r.second};
        }
        return find_or_append(key, std::forward<Args>(args)...);
    }
    template <class A, class... Rest>
    [[nodiscard]] static auto emplace_key(A const& a, Rest const&... /*rest*/) -> Key const& {
        if constexpr (sizeof...(Rest) == 0) {
            return get_key(a);
        } else {
            return a;
        }
    }

    template <class V>
    auto do_insert(V&& value) -> std::pair<iterator, bool> {
        return do_emplace(get_key(value), std::forward<V>(value));
    }

    template <class K, class M>
    auto do_insert_or_assign(K&& key, M&& mapped) -> std::pair<iterator, bool> {
        auto r = do_try_emplace(std::forward<K>(key), std::forward<M>(mapped));
        if (!r.second) {
            r.first->second = std::forward<M>(mapped); // NOLINT(bugprone-use-after-move) not moved if nothing was inserted
        }
        return r;
    }

    template <class K>
    auto do_erase_key(K const& key) -> std::size_t {
        if (is_inline()) {
            auto* it = const_cast<value_type*>(find_inline(key)); // NOLINT(cppcoreguidelines-pro-type-const-cast)
            if (it == inline_data() + m_count) {
                return 0;
            }
            erase_small(it, inline_data());
            return 1;
        }
        if (is_large()) {
            return large().erase(key);
        }
        auto* values = block_values(block());
        auto* it = const_cast<value_type*>(find_block(key, fingerprint(key))); // NOLINT(cppcoreguidelines-pro-type-const-cast)
        if (it == nullptr) {
            return 0;
        }
        erase_small(it, values);
        return 1;
    }

    // Small only: moves the last element into the hole.
    void erase_small(value_type* at, value_type* values) {
        auto* last = values + (m_count - 1);
        if (at != last) {
            *at = std::move(*last);
        }
        if (is_block()) {
            auto* fingerprints = block_fingerprints(block());
            fingerprints[at - values] = fingerprints[m_count - 1];
            fingerprints[m_count - 1] = 0;
        }
        alloc_traits::destroy(alloc_ref(), last);
        --m_count;
    }

    template <class It>
    [[nodiscard]] static auto range_at(It it, It last) -> std::pair<It, It> {
        return {it, it == last ? it : it + 1};
    }

    template <class K>
    auto do_at(K const& key) const -> value_type const& {
        auto const* it = do_find(key);
        if (it == data() + size()) {
            on_error_key_not_found();
        }
        return *it;
    }

public:
    // construction ///////////////////////////////////////////////////////////

    // hasher_obj and not hash: the class inherits from Hash, and gcc warns that a parameter hides the
    // name of a base class.

    // m_storage is left uninitialized on purpose, here and below. Not "= default": then small_table()
    // would write zeros over all of it.
    // NOLINTBEGIN(cppcoreguidelines-pro-type-member-init,hicpp-member-init)
    // NOLINTNEXTLINE(hicpp-use-equals-default,modernize-use-equals-default)
    small_table() noexcept(std::is_nothrow_default_constructible_v<Hash> &&
                           std::is_nothrow_default_constructible_v<KeyEqual> &&
                           std::is_nothrow_default_constructible_v<Allocator>) {}

    // As for map, capacity says how many elements to make room for; up to N need nothing.
    explicit small_table(std::size_t capacity,
                         Hash const& hasher_obj = Hash(),
                         KeyEqual const& equal_obj = KeyEqual(),
                         allocator_type const& alloc = allocator_type())
        : ebo<Hash, 0>(hasher_obj)
        , ebo<KeyEqual, 1>(equal_obj)
        , ebo<Allocator, 2>(alloc) {
        reserve(capacity);
    }
    // NOLINTEND(cppcoreguidelines-pro-type-member-init,hicpp-member-init)

    explicit small_table(allocator_type const& alloc)
        : small_table(Hash(), KeyEqual(), alloc) {}

    // The delegated-to constructor has finished when the body runs, so a throw in there runs the
    // destructor; the same goes for every constructor below that fills the table.
    template <class InputIt, class = if_iterator<InputIt>>
    small_table(InputIt first,
                InputIt last,
                std::size_t capacity = 0,
                Hash const& hasher_obj = Hash(),
                KeyEqual const& equal_obj = KeyEqual(),
                allocator_type const& alloc = allocator_type())
        : small_table(capacity, hasher_obj, equal_obj, alloc) {
        insert(first, last);
    }

    small_table(std::initializer_list<value_type> init,
                std::size_t capacity = 0,
                Hash const& hasher_obj = Hash(),
                KeyEqual const& equal_obj = KeyEqual(),
                allocator_type const& alloc = allocator_type())
        : small_table(init.begin(), init.end(), capacity, hasher_obj, equal_obj, alloc) {}

    // the same with the allocator at the end and defaults for what is left out, as the standard has them
    small_table(std::size_t capacity, allocator_type const& alloc)
        : small_table(capacity, Hash(), KeyEqual(), alloc) {}
    small_table(std::size_t capacity, Hash const& hasher_obj, allocator_type const& alloc)
        : small_table(capacity, hasher_obj, KeyEqual(), alloc) {}
    template <class InputIt, class = if_iterator<InputIt>>
    small_table(InputIt first, InputIt last, std::size_t capacity, allocator_type const& alloc)
        : small_table(first, last, capacity, Hash(), KeyEqual(), alloc) {}
    template <class InputIt, class = if_iterator<InputIt>>
    small_table(InputIt first, InputIt last, std::size_t capacity, Hash const& hasher_obj, allocator_type const& alloc)
        : small_table(first, last, capacity, hasher_obj, KeyEqual(), alloc) {}
    small_table(std::initializer_list<value_type> init, std::size_t capacity, allocator_type const& alloc)
        : small_table(init, capacity, Hash(), KeyEqual(), alloc) {}
    small_table(std::initializer_list<value_type> init,
                std::size_t capacity,
                Hash const& hasher_obj,
                allocator_type const& alloc)
        : small_table(init, capacity, hasher_obj, KeyEqual(), alloc) {}

    small_table(small_table const& other)
        : small_table(other, alloc_traits::select_on_container_copy_construction(other.alloc_ref())) {}

    small_table(small_table const& other, allocator_type const& alloc)
        : small_table(other.hash_ref(), other.equal_ref(), alloc) {
        copy_elements(other);
    }

    // The source is left empty and inline, with its allocator, and its hash and key_equal moved from.
    small_table(small_table&& other) noexcept(nothrow_move)
        : small_table(other, other.alloc_ref(), std::bool_constant<nothrow_move>()) {}

    // NOLINTNEXTLINE(cppcoreguidelines-rvalue-reference-param-not-moved) take_elements() moves it
    small_table(small_table&& other,
                allocator_type const& alloc) noexcept(nothrow_move && alloc_traits::is_always_equal::value)
        : small_table(other, alloc, std::bool_constant<nothrow_move && alloc_traits::is_always_equal::value>()) {}

    ~small_table() {
        destroy_all();
    }

    auto operator=(small_table const& other) -> small_table& {
        if (&other != this) {
            constexpr auto propagate = alloc_traits::propagate_on_container_copy_assignment::value;
            auto copy = small_table(other, propagate ? other.alloc_ref() : alloc_ref());
            replace_with<propagate>(copy);
        }
        return *this;
    }

    auto operator=(small_table&& other) noexcept(nothrow_assign && alloc_traits::is_always_equal::value) -> small_table& {
        if (&other != this) {
            constexpr auto propagate = alloc_traits::propagate_on_container_move_assignment::value;
            replace_with<propagate>(other);
        }
        return *this;
    }

    auto operator=(std::initializer_list<value_type> init) -> small_table& {
        clear();
        insert(init.begin(), init.end());
        return *this;
    }

private:
    // Empty and inline, without the reserve() of the public constructor: nothing to make room for.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-member-init,hicpp-member-init) m_storage, on purpose
    small_table(Hash hasher_obj, KeyEqual equal_obj, allocator_type const& alloc)
        : ebo<Hash, 0>(std::move(hasher_obj))
        , ebo<KeyEqual, 1>(std::move(equal_obj))
        , ebo<Allocator, 2>(alloc) {}

    // As std::move_if_noexcept: a copy if the table can still fail to take the elements, since other
    // needs its hash and key_equal then.
    template <class F, bool Nothrow>
    using taken_t = std::conditional_t<Nothrow || !std::is_copy_constructible_v<F>, F&&, F const&>;

    // Takes everything from other but the allocator.
    template <bool Nothrow>
    small_table(small_table& other, allocator_type const& alloc, std::bool_constant<Nothrow> /*nothrow*/)
        : small_table(static_cast<taken_t<Hash, Nothrow>>(static_cast<ebo<Hash, 0>&>(other).get()),
                      static_cast<taken_t<KeyEqual, Nothrow>>(static_cast<ebo<KeyEqual, 1>&>(other).get()),
                      alloc) {
        take_elements(other);
    }

    // Leaves other empty. If it throws *this is empty, and other as take_elements() leaves it: its hash
    // and key_equal are only moved once it is empty.
    template <bool TakeAllocator>
    void replace_with(small_table& other) {
        destroy_all();
        if constexpr (TakeAllocator) {
            move_base<ebo<Allocator, 2>>(other);
        }
        auto on_throw = emptier(this);
        take_elements(other);
        move_base<ebo<Hash, 0>>(other);
        move_base<ebo<KeyEqual, 1>>(other);
        on_throw.set(nullptr);
    }

    template <class B>
    void move_base(small_table& other) {
        if constexpr (!std::is_empty_v<B>) {
            static_cast<B&>(*this) = std::move(static_cast<B&>(other));
        }
    }

public:
    // Allocators that are not equal and do not propagate cannot trade blocks; the elements move then.
    void swap(small_table& other) noexcept(nothrow_assign && (alloc_traits::is_always_equal::value ||
                                                              alloc_traits::propagate_on_container_swap::value)) {
        if (&other != this) {
            auto theirs = small_table(std::move(other));
            if constexpr (alloc_traits::propagate_on_container_swap::value) {
                auto ours = small_table(std::move(*this));
                using std::swap; // allocators that propagate on swap only have to be swappable
                swap(alloc_ref(), other.alloc_ref());
                other.template replace_with<false>(ours);
            } else {
                other.template replace_with<false>(*this);
            }
            replace_with<false>(theirs);
        }
    }

    friend void swap(small_table& a, small_table& b) noexcept(noexcept(a.swap(b))) {
        a.swap(b);
    }

    // iterators and capacity /////////////////////////////////////////////////

    [[nodiscard]] auto data() const noexcept -> value_type const* {
        if (is_inline()) {
            return inline_data();
        }
        return is_block() ? block_values(block()) : large().values().data();
    }
    [[nodiscard]] auto data() noexcept -> iterator {
        return mutable_data();
    }
    auto begin() noexcept -> iterator {
        return mutable_data();
    }
    auto begin() const noexcept -> const_iterator {
        return data();
    }
    auto cbegin() const noexcept -> const_iterator {
        return data();
    }
    auto end() noexcept -> iterator {
        return const_cast<value_type*>(std::as_const(*this).end()); // NOLINT(cppcoreguidelines-pro-type-const-cast)
    }
    auto end() const noexcept -> const_iterator {
        if (is_inline()) {
            return inline_data() + m_count;
        }
        return is_block() ? block_values(block()) + m_count : large().values().data() + large().size();
    }
    auto cend() const noexcept -> const_iterator {
        return end();
    }
    [[nodiscard]] auto size() const noexcept -> std::size_t {
        return is_large() ? large().size() : m_count;
    }
    [[nodiscard]] auto empty() const noexcept -> bool {
        return size() == 0;
    }
    [[nodiscard]] static constexpr auto max_size() noexcept -> std::size_t {
        return large_type::max_size();
    }
    // Whether the elements are inside the object.
    [[nodiscard]] auto is_small() const noexcept -> bool {
        return is_inline();
    }

    void reserve(std::size_t wanted) {
        if (is_large()) {
            large().reserve(wanted);
        } else if (wanted > capacity()) {
            if constexpr (N < max_block_size) {
                if (wanted <= max_block_size) {
                    move_to_block(block_capacity_for(wanted), 0);
                    return;
                }
            }
            make_large(wanted);
        }
    }

    // modifiers //////////////////////////////////////////////////////////////

    // Keeps what has been allocated.
    void clear() noexcept {
        if (is_large()) {
            large().clear();
        } else {
            if (is_block()) {
                std::memset(block_fingerprints(block()), 0, m_count);
            }
            destroy_elements(small_data());
        }
    }

    auto insert(value_type const& value) -> std::pair<iterator, bool> {
        return do_insert(value);
    }
    auto insert(value_type&& value) -> std::pair<iterator, bool> {
        return do_insert(std::move(value));
    }
    template <class P, std::enable_if_t<std::is_constructible_v<value_type, P&&>, bool> = true>
    auto insert(P&& value) -> std::pair<iterator, bool> {
        return emplace(std::forward<P>(value));
    }
    // The hint is ignored; it is here for std::inserter.
    auto insert(const_iterator /*hint*/, value_type const& value) -> iterator {
        return do_insert(value).first;
    }
    auto insert(const_iterator /*hint*/, value_type&& value) -> iterator {
        return do_insert(std::move(value)).first;
    }
    template <class InputIt>
    void insert(InputIt first, InputIt last) {
        for (; first != last; ++first) {
            emplace(*first);
        }
    }
    void insert(std::initializer_list<value_type> init) {
        insert(init.begin(), init.end());
    }

    template <class... Args>
    auto emplace(Args&&... args) -> std::pair<iterator, bool> {
        if constexpr (emplace_key_first_v<Args...>) {
            // the key is looked up first, and arguments whose key is present are left as they were
            return do_emplace(emplace_key(args...), std::forward<Args>(args)...);
        } else {
            auto value = new_value(*this, std::forward<Args>(args)...);
            return do_insert(std::move(value.get()));
        }
    }
    template <class... Args>
    auto emplace_hint(const_iterator /*hint*/, Args&&... args) -> iterator {
        return emplace(std::forward<Args>(args)...).first;
    }

    template <class... Args, typename Q = T, std::enable_if_t<is_map_v<Q>, bool> = true>
    auto try_emplace(Key const& key, Args&&... args) -> std::pair<iterator, bool> {
        return do_try_emplace(key, std::forward<Args>(args)...);
    }
    template <class... Args, typename Q = T, std::enable_if_t<is_map_v<Q>, bool> = true>
    auto try_emplace(Key&& key, Args&&... args) -> std::pair<iterator, bool> {
        return do_try_emplace(std::move(key), std::forward<Args>(args)...);
    }
    template <class K,
              class... Args,
              typename Q = T,
              class H = Hash,
              class KE = KeyEqual,
              std::enable_if_t<is_map_v<Q> && is_transparent_v<H, KE>, bool> = true>
    auto try_emplace(K&& key, Args&&... args) -> std::pair<iterator, bool> {
        return do_try_emplace(std::forward<K>(key), std::forward<Args>(args)...);
    }

    template <class M, typename Q = T, std::enable_if_t<is_map_v<Q>, bool> = true>
    auto insert_or_assign(Key const& key, M&& mapped) -> std::pair<iterator, bool> {
        return do_insert_or_assign(key, std::forward<M>(mapped));
    }
    template <class M, typename Q = T, std::enable_if_t<is_map_v<Q>, bool> = true>
    auto insert_or_assign(Key&& key, M&& mapped) -> std::pair<iterator, bool> {
        return do_insert_or_assign(std::move(key), std::forward<M>(mapped));
    }

    template <class K,
              class M,
              typename Q = T,
              class H = Hash,
              class KE = KeyEqual,
              std::enable_if_t<is_map_v<Q> && is_transparent_v<H, KE>, bool> = true>
    auto insert_or_assign(K&& key, M&& mapped) -> std::pair<iterator, bool> {
        return do_insert_or_assign(std::forward<K>(key), std::forward<M>(mapped));
    }

    // Moves the last element into the hole and returns an iterator to the same position.
    // Only for exactly an iterator: that is a pointer here, which 0, nullptr and pointers used as keys
    // convert to.
    template <class It, std::enable_if_t<std::is_same_v<It, iterator> || std::is_same_v<It, const_iterator>, bool> = true>
    auto erase(It it) -> iterator {
        auto const pos = it - data();
        if (is_large()) {
            large().erase(large().begin() + pos);
        } else {
            erase_small(small_data() + pos, small_data());
        }
        return begin() + pos;
    }
    // Leaves the elements in the same order as map's: the hole is filled from the back, one element at
    // a time, and only then is the rest of the range cut off.
    auto erase(const_iterator first, const_iterator last) -> iterator {
        auto const from = first - data();
        auto const to = last - data();
        auto const behind = cend() - last;
        auto const mid = from + (to - from < behind ? to - from : behind);
        for (auto pos = from; pos != mid; ++pos) {
            erase(data() + pos);
        }
        for (auto pos = to; pos != mid;) {
            --pos;
            erase(data() + pos);
        }
        return begin() + from;
    }
    auto erase(Key const& key) -> std::size_t {
        return do_erase_key(key);
    }
    template <class K,
              class H = Hash,
              class KE = KeyEqual,
              std::enable_if_t<is_transparent_v<H, KE> && !std::is_same_v<K, iterator> && !std::is_same_v<K, const_iterator>,
                               bool> = true>
    auto erase(K const& key) -> std::size_t {
        return do_erase_key(key);
    }

    // lookup /////////////////////////////////////////////////////////////////

    auto find(Key const& key) -> iterator {
        return do_find_mutable(key);
    }
    auto find(Key const& key) const -> const_iterator {
        return do_find(key);
    }
    template <class K, class H = Hash, class KE = KeyEqual, std::enable_if_t<is_transparent_v<H, KE>, bool> = true>
    auto find(K const& key) -> iterator {
        return do_find_mutable(key);
    }
    template <class K, class H = Hash, class KE = KeyEqual, std::enable_if_t<is_transparent_v<H, KE>, bool> = true>
    auto find(K const& key) const -> const_iterator {
        return do_find(key);
    }
    auto contains(Key const& key) const -> bool {
        return do_contains(key);
    }
    template <class K, class H = Hash, class KE = KeyEqual, std::enable_if_t<is_transparent_v<H, KE>, bool> = true>
    auto contains(K const& key) const -> bool {
        return do_contains(key);
    }
    auto count(Key const& key) const -> std::size_t {
        return contains(key) ? 1 : 0;
    }
    template <class K, class H = Hash, class KE = KeyEqual, std::enable_if_t<is_transparent_v<H, KE>, bool> = true>
    auto count(K const& key) const -> std::size_t {
        return contains(key) ? 1 : 0;
    }
    auto equal_range(Key const& key) -> std::pair<iterator, iterator> {
        return range_at(find(key), end());
    }
    auto equal_range(Key const& key) const -> std::pair<const_iterator, const_iterator> {
        return range_at(find(key), end());
    }
    template <class K, class H = Hash, class KE = KeyEqual, std::enable_if_t<is_transparent_v<H, KE>, bool> = true>
    auto equal_range(K const& key) -> std::pair<iterator, iterator> {
        return range_at(find(key), end());
    }
    template <class K, class H = Hash, class KE = KeyEqual, std::enable_if_t<is_transparent_v<H, KE>, bool> = true>
    auto equal_range(K const& key) const -> std::pair<const_iterator, const_iterator> {
        return range_at(find(key), end());
    }

    template <typename Q = T, std::enable_if_t<is_map_v<Q>, bool> = true>
    auto at(Key const& key) -> Q& {
        return const_cast<Q&>(do_at(key).second); // NOLINT(cppcoreguidelines-pro-type-const-cast)
    }
    template <typename Q = T, std::enable_if_t<is_map_v<Q>, bool> = true>
    auto at(Key const& key) const -> Q const& {
        return do_at(key).second;
    }
    template <typename Q = T, std::enable_if_t<is_map_v<Q>, bool> = true>
    auto operator[](Key const& key) -> Q& {
        return try_emplace(key).first->second;
    }
    template <typename Q = T, std::enable_if_t<is_map_v<Q>, bool> = true>
    auto operator[](Key&& key) -> Q& {
        return try_emplace(std::move(key)).first->second;
    }

    template <class K,
              typename Q = T,
              class H = Hash,
              class KE = KeyEqual,
              std::enable_if_t<is_map_v<Q> && is_transparent_v<H, KE>, bool> = true>
    auto at(K const& key) -> Q& {
        return const_cast<Q&>(do_at(key).second); // NOLINT(cppcoreguidelines-pro-type-const-cast)
    }
    template <class K,
              typename Q = T,
              class H = Hash,
              class KE = KeyEqual,
              std::enable_if_t<is_map_v<Q> && is_transparent_v<H, KE>, bool> = true>
    auto at(K const& key) const -> Q const& {
        return do_at(key).second;
    }
    template <class K,
              typename Q = T,
              class H = Hash,
              class KE = KeyEqual,
              std::enable_if_t<is_map_v<Q> && is_transparent_v<H, KE>, bool> = true>
    auto operator[](K&& key) -> Q& {
        return do_try_emplace(std::forward<K>(key)).first->second;
    }

    // observers //////////////////////////////////////////////////////////////

    auto hash_function() const -> hasher {
        return hash_ref();
    }
    auto key_eq() const -> key_equal {
        return equal_ref();
    }
    auto get_allocator() const noexcept -> allocator_type {
        return alloc_ref();
    }

    friend auto operator==(small_table const& a, small_table const& b) -> bool {
        if (&a == &b) {
            return true;
        }
        if (a.size() != b.size()) {
            return false;
        }
        for (auto const& entry : b) {
            auto it = a.find(get_key(entry));
            if (it == a.end()) {
                return false;
            }
            if constexpr (is_map_v<T>) {
                if (!(entry.second == it->second)) {
                    return false;
                }
            }
        }
        return true;
    }
    friend auto operator!=(small_table const& a, small_table const& b) -> bool {
        return !(a == b);
    }
};

#if defined(_MSC_VER)
#    pragma warning(pop)
#endif

} // namespace detail

template <class Key,
          class T,
          std::size_t N = 4,
          class Hash = hash<Key>,
          class KeyEqual = std::equal_to<Key>,
          class Allocator = std::allocator<std::pair<Key, T>>>
using small_map = detail::small_table<Key, T, N, Hash, KeyEqual, Allocator>;

template <class Key,
          std::size_t N = 4,
          class Hash = hash<Key>,
          class KeyEqual = std::equal_to<Key>,
          class Allocator = std::allocator<Key>>
using small_set = detail::small_table<Key, void, N, Hash, KeyEqual, Allocator>;

} // namespace ANKERL_UNORDERED_DENSE_NAMESPACE
} // namespace ankerl::unordered_dense

#undef ANKERL_UNORDERED_DENSE_EMPTY_BASES

namespace std { // NOLINT(cert-dcl58-cpp)

template <class Key, class T, size_t N, class Hash, class KeyEqual, class Allocator, class Pred>
// NOLINTNEXTLINE(cert-dcl58-cpp)
auto erase_if(ankerl::unordered_dense::detail::small_table<Key, T, N, Hash, KeyEqual, Allocator>& map, Pred pred) -> size_t {
    auto const old_size = map.size();
    for (auto idx = old_size; idx != 0;) {
        --idx;
        if (pred(*(map.begin() + static_cast<ptrdiff_t>(idx)))) {
            map.erase(map.cbegin() + static_cast<ptrdiff_t>(idx));
        }
    }
    return old_size - map.size();
}

} // namespace std

#endif
