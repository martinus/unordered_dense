///////////////////////// ankerl::unordered_dense::realloc_vector /////////////////////////

// An opt-in value container that grows with realloc.
// Version 5.5.0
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
#ifndef ANKERL_UNORDERED_DENSE_REALLOC_VECTOR_H // NOLINT(llvm-header-guard)
#define ANKERL_UNORDERED_DENSE_REALLOC_VECTOR_H

// A separate header rather than a section of unordered_dense.h, because it is an opt-in whose one
// trick relies on something the standard does not promise (see is_trivially_relocatable below).
#include "unordered_dense.h" // for the version namespace and ANKERL_UNORDERED_DENSE_HAS_EXCEPTIONS

#include <array>       // for array
#include <cstddef>     // for size_t, ptrdiff_t, max_align_t
#include <cstdlib>     // for malloc, realloc, free, abort
#include <cstring>     // for memcpy
#include <functional>  // for equal_to
#include <iterator>    // for distance, iterator_traits
#include <limits>      // for numeric_limits
#include <memory>      // for allocator, destroy_n, uninitialized_copy, unique_ptr, shared_ptr, weak_ptr
#include <new>         // for bad_alloc, placement new
#include <optional>    // for optional
#include <string>      // for basic_string
#include <tuple>       // for tuple
#include <type_traits> // for bool_constant, is_trivially_move_constructible_v, ...
#include <utility>     // for move, forward, exchange, swap, pair
#include <variant>     // for variant
#include <vector>      // for vector

#if ANKERL_UNORDERED_DENSE_HAS_EXCEPTIONS()
#    include <stdexcept> // for length_error
#endif

namespace ankerl::unordered_dense {
inline namespace ANKERL_UNORDERED_DENSE_NAMESPACE {

// Whether an object of type T may be moved to another address by copying its bytes, without
// running its move constructor at the new address or its destructor at the old one. That is what
// realloc does to every element when it moves a block.
//
// The default answer is a trivial move constructor and a trivial destructor: the move constructor
// copies the bytes anyway, and there is nothing to undo at the old address. Unlike
// std::is_trivially_copyable this does not ask about assignment, which relocation never does, so
// `std::pair<std::uint64_t, std::uint64_t>` -- whose copy and move *assignment* are user-provided in
// libstdc++ and libc++ -- is relocatable here and not trivially copyable there. (MSVC's pair
// declares its copy assignment deleted and is trivially copyable; it is relocatable either way.)
//
// The standard only promises byte copies for trivially copyable types, so for a pair this is
// formally outside it. In practice every compiler does what the bytes say, and the same assumption
// is what boost::unordered_flat_map's copy (trivially copy-constructible, memcpy) and folly's
// fbvector (IsRelocatable, std::pair of relocatable members) ship. The compiler builtins
// (__is_trivially_relocatable, __builtin_is_cpp_trivially_relocatable) are deliberately not used:
// abseil documents three ways in which clang's answer is wrong on some platform.
//
// Specialize it to true for a type of your own that holds no pointer into itself and whose move
// constructor plus destructor are equivalent to a byte copy, e.g. a type that holds a
// std::unique_ptr; or declare `using IsRelocatable = std::true_type;` in the class, folly's
// spelling, which is honoured too. Declaring it for a type where that is false is undefined
// behaviour that will show up: libstdc++'s std::string with a short string points into itself, and
// is not relocatable.
//
// Below the trait, the standard library types whose relocatability follows from what they hold, on
// every standard library and in every build mode: std::pair, std::tuple, std::optional,
// std::variant and std::array when all of their elements are relocatable, std::unique_ptr when its
// pointer and its deleter are, std::shared_ptr and std::weak_ptr always (two pointers, and nothing
// points back at them). So a specialization for the mapped type of a realloc_map reaches the pair
// the map stores.
//
// std::vector and std::basic_string depend on the library and the build mode: they are relocatable
// where nothing points back at them (detail::std_vector_relocates and detail::std_string_relocates
// below say where) and their allocator and its pointer are relocatable. libc++ 19 and later declare
// both relocatable themselves (__trivially_relocatable).
namespace detail {

template <class T, class = void>
struct declares_relocatable : std::false_type {};

template <class T>
struct declares_relocatable<T, std::void_t<typename T::IsRelocatable>>
    : std::is_same<typename T::IsRelocatable, std::true_type> {};

} // namespace detail

template <class T>
struct is_trivially_relocatable
    : std::bool_constant<(std::is_trivially_move_constructible_v<T> && std::is_trivially_destructible_v<T>) ||
                         detail::declares_relocatable<T>::value> {};

template <class T>
inline constexpr bool is_trivially_relocatable_v = is_trivially_relocatable<T>::value;

template <class A, class B>
struct is_trivially_relocatable<std::pair<A, B>>
    : std::bool_constant<is_trivially_relocatable_v<A> && is_trivially_relocatable_v<B>> {};

template <class... Ts>
struct is_trivially_relocatable<std::tuple<Ts...>> : std::bool_constant<(is_trivially_relocatable_v<Ts> && ...)> {};

template <class T>
struct is_trivially_relocatable<std::optional<T>> : std::bool_constant<is_trivially_relocatable_v<T>> {};

template <class... Ts>
struct is_trivially_relocatable<std::variant<Ts...>> : std::bool_constant<(is_trivially_relocatable_v<Ts> && ...)> {};

template <class T, std::size_t N>
struct is_trivially_relocatable<std::array<T, N>> : std::bool_constant<is_trivially_relocatable_v<T>> {};

// What libc++ itself declares: a unique_ptr is its pointer and its deleter.
template <class T, class D>
struct is_trivially_relocatable<std::unique_ptr<T, D>>
    : std::bool_constant<is_trivially_relocatable_v<typename std::unique_ptr<T, D>::pointer> &&
                         is_trivially_relocatable_v<D>> {};

template <class T>
struct is_trivially_relocatable<std::shared_ptr<T>> : std::true_type {};

template <class T>
struct is_trivially_relocatable<std::weak_ptr<T>> : std::true_type {};

// Empty, but libstdc++ writes its copy constructor and destructor itself, so the default rule would
// say no, and with it to every std::vector and std::basic_string.
template <class T>
struct is_trivially_relocatable<std::allocator<T>> : std::true_type {};

namespace detail {

// The three libraries by name, so that one this was never checked against says no. A debug mode
// that tracks iterators keeps a list or a proxy that points back at the container: _GLIBCXX_DEBUG,
// libc++'s old debug mode (gone in libc++ 17, and libc++ 15 and 16 can turn it on in __config_site,
// which the includes above have read), MSVC's _ITERATOR_DEBUG_LEVEL != 0 (a debug build's default).
#if (defined(__GLIBCXX__) || defined(_LIBCPP_VERSION) || defined(_MSVC_STL_VERSION)) && !defined(_GLIBCXX_DEBUG) && \
    !defined(_LIBCPP_DEBUG) && !defined(_LIBCPP_ENABLE_DEBUG_MODE) &&                                               \
    !(defined(_ITERATOR_DEBUG_LEVEL) && _ITERATOR_DEBUG_LEVEL != 0)
inline constexpr bool std_vector_relocates = true;
#else
inline constexpr bool std_vector_relocates = false;
#endif

// libstdc++'s string points into itself whenever it is short. Under AddressSanitizer a string's
// annotations can cover a short string's buffer, which is inside the object, and only its destructor
// unpoisons it: libc++ 19 to 21 declare basic_string not relocatable under ASan for that reason
// (libc++ 23 annotates only a long string's heap block), and MSVC's is left out the same way,
// unchecked. std::vector's annotations are on its heap block, which a relocation does not touch.
// Two #if for clang's ASan: gcc 7's preprocessor rejects `defined(__has_feature) && __has_feature(x)`.
#if (!defined(_LIBCPP_VERSION) && !defined(_MSVC_STL_VERSION)) || defined(__SANITIZE_ADDRESS__)
inline constexpr bool std_string_relocates = false;
#elif defined(__has_feature)
#    if __has_feature(address_sanitizer)
inline constexpr bool std_string_relocates = false;
#    else
inline constexpr bool std_string_relocates = std_vector_relocates;
#    endif
#else
inline constexpr bool std_string_relocates = std_vector_relocates;
#endif

template <class A>
inline constexpr bool allocator_relocates =
    is_trivially_relocatable_v<A> && is_trivially_relocatable_v<typename std::allocator_traits<A>::pointer>;

} // namespace detail

template <class T, class A>
struct is_trivially_relocatable<std::vector<T, A>>
    : std::bool_constant<detail::std_vector_relocates && detail::allocator_relocates<A>> {};

template <class C, class Tr, class A>
struct is_trivially_relocatable<std::basic_string<C, Tr, A>>
    : std::bool_constant<detail::std_string_relocates && detail::allocator_relocates<A>> {};

namespace detail {

// realloc_vector's iterator, a pointer in a class as std::vector's is. A raw pointer converts to
// bool and to void const*, so for a map whose key can be made from one, try_emplace(hint, key, value)
// also matched try_emplace(key, args...) and did not compile.
template <class U>
class realloc_vector_iterator {
    U* m_ptr = nullptr;

    template <class>
    friend class realloc_vector_iterator;

public:
    using iterator_category = std::random_access_iterator_tag;
#if defined(__cpp_lib_ranges)
    using iterator_concept = std::contiguous_iterator_tag;
#endif
    using value_type = std::remove_const_t<U>;
    using difference_type = std::ptrdiff_t;
    using pointer = U*;
    using reference = U&;

    realloc_vector_iterator() noexcept = default;

    explicit realloc_vector_iterator(U* ptr) noexcept
        : m_ptr(ptr) {}

    // iterator to const_iterator, and not the other way
    template <class V, std::enable_if_t<std::is_same_v<V const, U> && !std::is_same_v<V, U>, bool> = true>
    // NOLINTNEXTLINE(google-explicit-constructor,hicpp-explicit-conversions)
    realloc_vector_iterator(realloc_vector_iterator<V> const& other) noexcept
        : m_ptr(other.m_ptr) {}

    [[nodiscard]] auto operator*() const noexcept -> U& {
        return *m_ptr;
    }
    [[nodiscard]] auto operator->() const noexcept -> U* {
        return m_ptr;
    }
    [[nodiscard]] auto operator[](difference_type n) const noexcept -> U& {
        return m_ptr[n];
    }

    auto operator++() noexcept -> realloc_vector_iterator& {
        ++m_ptr;
        return *this;
    }
    auto operator++(int) noexcept -> realloc_vector_iterator {
        auto tmp = *this;
        ++m_ptr;
        return tmp;
    }
    auto operator--() noexcept -> realloc_vector_iterator& {
        --m_ptr;
        return *this;
    }
    auto operator--(int) noexcept -> realloc_vector_iterator {
        auto tmp = *this;
        --m_ptr;
        return tmp;
    }
    auto operator+=(difference_type n) noexcept -> realloc_vector_iterator& {
        m_ptr += n;
        return *this;
    }
    auto operator-=(difference_type n) noexcept -> realloc_vector_iterator& {
        m_ptr -= n;
        return *this;
    }

    // Hidden friends: an iterator compared with a const_iterator converts to the latter, whose
    // friends are the only ones that take both.
    [[nodiscard]] friend auto operator+(realloc_vector_iterator it, difference_type n) noexcept -> realloc_vector_iterator {
        return it += n;
    }
    [[nodiscard]] friend auto operator+(difference_type n, realloc_vector_iterator it) noexcept -> realloc_vector_iterator {
        return it += n;
    }
    [[nodiscard]] friend auto operator-(realloc_vector_iterator it, difference_type n) noexcept -> realloc_vector_iterator {
        return it -= n;
    }
    [[nodiscard]] friend auto operator-(realloc_vector_iterator const& a, realloc_vector_iterator const& b) noexcept
        -> difference_type {
        return a.m_ptr - b.m_ptr;
    }
    [[nodiscard]] friend auto operator==(realloc_vector_iterator const& a, realloc_vector_iterator const& b) noexcept -> bool {
        return a.m_ptr == b.m_ptr;
    }
    [[nodiscard]] friend auto operator!=(realloc_vector_iterator const& a, realloc_vector_iterator const& b) noexcept -> bool {
        return a.m_ptr != b.m_ptr;
    }
    [[nodiscard]] friend auto operator<(realloc_vector_iterator const& a, realloc_vector_iterator const& b) noexcept -> bool {
        return a.m_ptr < b.m_ptr;
    }
    [[nodiscard]] friend auto operator>(realloc_vector_iterator const& a, realloc_vector_iterator const& b) noexcept -> bool {
        return a.m_ptr > b.m_ptr;
    }
    [[nodiscard]] friend auto operator<=(realloc_vector_iterator const& a, realloc_vector_iterator const& b) noexcept -> bool {
        return a.m_ptr <= b.m_ptr;
    }
    [[nodiscard]] friend auto operator>=(realloc_vector_iterator const& a, realloc_vector_iterator const& b) noexcept -> bool {
        return a.m_ptr >= b.m_ptr;
    }
};

} // namespace detail

// A value container for the map that grows its block with realloc instead of allocate, move, free.
// Pass it as the AllocatorOrContainer parameter, or use realloc_map / realloc_set below:
//
//     ankerl::unordered_dense::map<K, V, ankerl::unordered_dense::hash<K>, std::equal_to<K>,
//                                  ankerl::unordered_dense::realloc_vector<std::pair<K, V>>>
//
// What it is for. Building a large map whose values are relocatable. With glibc, a block past the
// mmap threshold is grown by mremap, which moves the pages instead of copying and faulting in new
// ones, and a smaller block is often grown in place. A map build + destroy measured against the
// same map on std::vector, Ryzen 9 7950X, clang 23, glibc's default malloc settings, time ratio
// (below 1 is faster): 16 byte pairs 0.97 at 250000 entries, 0.92 at 1M, 0.82 at 4M, 0.85 at 16M;
// 72 byte pairs 0.41, 0.54, 0.61, 0.65; gcc 16 within 0.03 of each. Peak memory 0.76-0.83, because
// the old and the new block do not have to exist at the same time. From 4M entries (1M for the 72
// byte pairs) that is within a few percent of reserving the values in advance (notes/index-design.md,
// "A value container that grows with realloc", and "realloc_vector timed on its final code").
// Lookups and iteration run std::vector's code: the score's find and iterate workloads within
// 0.998-1.001 of its instructions and within 1% of its time, under clang and gcc
// (notes/index-design.md, "realloc_vector's growth is at the reserved ceiling").
//
// What it does not do. It allocates with malloc and never with an allocator, because the allocator
// interface has no way to grow a block in place -- so the values cannot be put on pmr, on
// huge_page_allocator, or on a replaced global operator new. allocator_type is std::allocator only
// so that the index has an allocator to take, and the index allocates through it. For huge pages, ask glibc's malloc instead:
// GLIBC_TUNABLES=glibc.malloc.hugetlb=1 took a build of 4M 16 byte pairs from 390000 page faults
// to 25000. A T that is not relocatable gets the std::vector behaviour: a new block, the elements
// moved over with move_if_noexcept, the old block freed. A T aligned beyond max_align_t is
// rejected, since malloc does not align for it. Like std::vector, it can be named with an
// incomplete T (struct node { realloc_vector<node> children; };); T has to be complete where the
// container is used.
//
// Exception guarantees are std::vector's:
// - emplace_back, push_back, reserve, shrink_to_fit and copy assignment leave the container as it
//   was when they throw: elements, size, capacity and data(). The one exception is a T that is
//   neither relocatable nor copyable and whose move constructor may throw: its elements have to be
//   moved, and a throw halfway leaves some of them moved from (size and capacity still unchanged).
//   The container, not the arguments: a relocatable element that grows the block is made from them
//   first, so what was moved in is lost when there is no memory. Only push_back(T&&) gives it back.
// - assign leaves a valid container that may hold only some of the new elements, or none.
// - A constructor that throws destroys and frees what it made.
// - The destructor, clear, pop_back, swap and the move operations do not throw; a T whose
//   destructor throws terminates, as in std::vector.
// - An argument of emplace_back may refer to an element of the container itself.
// A relocatable T is relocated and never moved when the block grows or shrinks, so its move
// constructor runs only where the caller asks for it (push_back(T&&)) and may throw.
template <class T>
class realloc_vector {
public:
    using value_type = T;
    using allocator_type = std::allocator<T>;
    using size_type = std::size_t;
    using difference_type = std::ptrdiff_t;
    using reference = T&;
    using const_reference = T const&;
    using pointer = T*;
    using const_pointer = T const*;
    using iterator = detail::realloc_vector_iterator<T>;
    using const_iterator = detail::realloc_vector_iterator<T const>;

    realloc_vector() noexcept = default;

    explicit realloc_vector(allocator_type const& /*alloc*/) noexcept {}

    // Delegating, so that the destructor runs if a copy throws halfway.
    realloc_vector(realloc_vector const& other)
        : realloc_vector() {
        append(other.m_data, other.m_end);
    }

    realloc_vector(realloc_vector const& other, allocator_type const& /*alloc*/)
        : realloc_vector(other) {}

    realloc_vector(realloc_vector&& other) noexcept
        : m_data(std::exchange(other.m_data, nullptr))
        , m_end(std::exchange(other.m_end, nullptr))
        , m_cap(std::exchange(other.m_cap, nullptr)) {}

    // The allocators are always equal, so this takes the block like the plain move.
    realloc_vector(realloc_vector&& other, allocator_type const& /*alloc*/) noexcept
        : realloc_vector(std::move(other)) {}

    template <class It, class = typename std::iterator_traits<It>::iterator_category>
    realloc_vector(It first, It last)
        : realloc_vector() {
        append(first, last);
    }

    // Copy and swap, so a throw leaves the target as it was. It always allocates, also where the
    // target's block has room that std::vector would reuse; that is the price of the guarantee.
    auto operator=(realloc_vector const& other) -> realloc_vector& {
        if (this != &other) {
            auto tmp = realloc_vector(other);
            swap(tmp);
        }
        return *this;
    }

    auto operator=(realloc_vector&& other) noexcept -> realloc_vector& {
        auto tmp = realloc_vector(std::move(other));
        swap(tmp);
        return *this;
    }

    ~realloc_vector() {
        // Here and not in the class body, so that naming the class does not need a complete T.
        static_assert(alignof(T) <= alignof(std::max_align_t), "realloc_vector's memory comes from malloc");
        static_assert(!std::is_const_v<T> && !std::is_volatile_v<T> && !std::is_reference_v<T>,
                      "realloc_vector holds plain objects");
        destroy_all();
        std::free(m_data); // NOLINT(cppcoreguidelines-no-malloc,cppcoreguidelines-owning-memory,hicpp-no-malloc)
    }

    [[nodiscard]] auto get_allocator() const noexcept -> allocator_type {
        return allocator_type();
    }

    void swap(realloc_vector& other) noexcept {
        std::swap(m_data, other.m_data);
        std::swap(m_end, other.m_end);
        std::swap(m_cap, other.m_cap);
    }

    friend void swap(realloc_vector& a, realloc_vector& b) noexcept {
        a.swap(b);
    }

    [[nodiscard]] auto data() noexcept -> T* {
        return m_data;
    }
    [[nodiscard]] auto data() const noexcept -> T const* {
        return m_data;
    }
    [[nodiscard]] auto size() const noexcept -> std::size_t {
        return static_cast<std::size_t>(m_end - m_data);
    }
    [[nodiscard]] auto empty() const noexcept -> bool {
        return m_end == m_data;
    }
    [[nodiscard]] auto capacity() const noexcept -> std::size_t {
        return static_cast<std::size_t>(m_cap - m_data);
    }
    [[nodiscard]] static constexpr auto max_size() noexcept -> std::size_t {
        // (max) in parentheses: <Windows.h> without NOMINMAX defines max as a macro
        return static_cast<std::size_t>((std::numeric_limits<std::ptrdiff_t>::max)()) / sizeof(T);
    }

    [[nodiscard]] auto begin() noexcept -> iterator {
        return iterator(m_data);
    }
    [[nodiscard]] auto begin() const noexcept -> const_iterator {
        return const_iterator(m_data);
    }
    [[nodiscard]] auto cbegin() const noexcept -> const_iterator {
        return const_iterator(m_data);
    }
    [[nodiscard]] auto end() noexcept -> iterator {
        return iterator(m_end);
    }
    [[nodiscard]] auto end() const noexcept -> const_iterator {
        return const_iterator(m_end);
    }
    [[nodiscard]] auto cend() const noexcept -> const_iterator {
        return const_iterator(m_end);
    }

    [[nodiscard]] auto operator[](std::size_t i) noexcept -> T& {
        return m_data[i];
    }
    [[nodiscard]] auto operator[](std::size_t i) const noexcept -> T const& {
        return m_data[i];
    }
    [[nodiscard]] auto front() noexcept -> T& {
        return m_data[0];
    }
    [[nodiscard]] auto front() const noexcept -> T const& {
        return m_data[0];
    }
    [[nodiscard]] auto back() noexcept -> T& {
        return m_end[-1];
    }
    [[nodiscard]] auto back() const noexcept -> T const& {
        return m_end[-1];
    }

    void reserve(std::size_t n) {
        if (n > capacity()) {
            if (n > max_size()) {
                on_error_length();
            }
            reallocate(n);
        }
    }

    void shrink_to_fit() {
        if (m_end == m_cap) {
            return;
        }
        if (m_end == m_data) {
            std::free(m_data); // NOLINT(cppcoreguidelines-no-malloc,cppcoreguidelines-owning-memory,hicpp-no-malloc)
            m_data = nullptr;
            m_end = nullptr;
            m_cap = nullptr;
            return;
        }
        reallocate(size());
    }

    template <class... Args>
    auto emplace_back(Args&&... args) -> T& {
        if (m_end == m_cap) {
            return emplace_back_grow(std::forward<Args>(args)...);
        }
        // NOLINTNEXTLINE(cppcoreguidelines-owning-memory) -- placement new; the block owns it
        auto* p = ::new (static_cast<void*>(m_end)) T(std::forward<Args>(args)...);
        ++m_end;
        return *p;
    }

    void push_back(T const& value) {
        emplace_back(value);
    }

    void push_back(T&& value) {
        emplace_back(std::move(value));
    }

    void pop_back() noexcept {
        --m_end;
        m_end->~T();
    }

    void clear() noexcept {
        destroy_all();
        m_end = m_data;
    }

    template <class It, class = typename std::iterator_traits<It>::iterator_category>
    void assign(It first, It last) {
        clear();
        append(first, last);
    }

private:
    // Three pointers, as in std::vector, rather than a pointer, a size and a capacity: end() is then
    // a load, where m_data + m_size costs a multiply for a T whose size is not a power of two, and a
    // find compared with end() paid up to 6% more instructions for it. The size layout let clang
    // unroll a loop over the map (0.54 of the cycles for 16 byte pairs), which std::vector does not
    // get either (notes/index-design.md, "realloc_vector's growth is at the reserved ceiling").
    T* m_data = nullptr;
    T* m_end = nullptr;
    T* m_cap = nullptr;

    [[noreturn]] static void on_error_out_of_memory() {
#if ANKERL_UNORDERED_DENSE_HAS_EXCEPTIONS()
        throw std::bad_alloc();
#else
        std::abort();
#endif
    }

    [[noreturn]] static void on_error_length() {
#if ANKERL_UNORDERED_DENSE_HAS_EXCEPTIONS()
        throw std::length_error("ankerl::unordered_dense::realloc_vector");
#else
        std::abort();
#endif
    }

    [[nodiscard]] static auto allocate_block(std::size_t n) -> T* {
        // NOLINTNEXTLINE(cppcoreguidelines-no-malloc,cppcoreguidelines-owning-memory,hicpp-no-malloc)
        auto* p = std::malloc(n * sizeof(T));
        if (p == nullptr) {
            on_error_out_of_memory();
        }
        return static_cast<T*>(p);
    }

    void destroy_all() noexcept {
        std::destroy(m_data, m_end);
    }

    // Takes over a block the elements were moved into, for a T that is not relocatable.
    void adopt(T* fresh, std::size_t new_capacity) noexcept {
        auto const n = size();
        if constexpr (!move_destroys()) {
            destroy_all();
        }
        std::free(m_data); // NOLINT(cppcoreguidelines-no-malloc,cppcoreguidelines-owning-memory,hicpp-no-malloc)
        m_data = fresh;
        m_end = fresh + n;
        m_cap = fresh + new_capacity;
    }

    // Twice the capacity, as libstdc++ grows a std::vector; that is the growth the measurements
    // were taken with. folly's fbvector grows by 1.5 between 4 KB and 128 KB so that jemalloc can
    // reuse or extend the freed block, which a block that realloc moves does not need.
    [[nodiscard]] auto grown_capacity() const -> std::size_t {
        auto const c = capacity();
        if (c == 0) {
            return 1;
        }
        if (c >= max_size()) {
            on_error_length();
        }
        if (c > max_size() / 2) {
            return max_size();
        }
        return c * 2;
    }

    // Whether moving an element also destroys the old one, in one pass over both blocks as
    // libstdc++'s vector does. Only for a move that cannot throw: otherwise a throw halfway has to
    // find the old elements intact, so they are destroyed afterwards, by adopt. A function and not a
    // constant, which would need T complete where the class is named.
    [[nodiscard]] static constexpr auto move_destroys() noexcept -> bool {
        return std::is_nothrow_move_constructible_v<T>;
    }

    // Moves the n elements at old into fresh, copying instead where a move could throw and a copy
    // exists, as std::vector does. On a throw, what was made in fresh is destroyed and the caller
    // still owns both blocks, the old one with its elements as they were.
    static void move_elements(T* old, std::size_t n, T* fresh) {
        if constexpr (move_destroys()) {
            for (std::size_t i = 0; i < n; ++i) {
                ::new (static_cast<void*>(fresh + i)) T(std::move(old[i]));
                old[i].~T();
            }
        } else {
            std::size_t i = 0;
#if ANKERL_UNORDERED_DENSE_HAS_EXCEPTIONS()
            try {
#endif
                for (; i < n; ++i) {
                    ::new (static_cast<void*>(fresh + i)) T(std::move_if_noexcept(old[i]));
                }
#if ANKERL_UNORDERED_DENSE_HAS_EXCEPTIONS()
            } catch (...) {
                std::destroy_n(fresh, i);
                throw;
            }
#endif
        }
    }

    // new_capacity >= size() and > 0. A failed realloc leaves the old block as it was; for a T that
    // is not relocatable the new block is made, filled, and only then taken over, so a throw leaves
    // the container as it was too.
    void reallocate(std::size_t new_capacity) {
        if constexpr (is_trivially_relocatable_v<T>) {
            auto const n = size();
            // NOLINTNEXTLINE(cppcoreguidelines-no-malloc,cppcoreguidelines-owning-memory,hicpp-no-malloc)
            auto* p = std::realloc(static_cast<void*>(m_data), new_capacity * sizeof(T));
            if (p == nullptr) {
                on_error_out_of_memory();
            }
            m_data = static_cast<T*>(p);
            m_end = m_data + n;
            m_cap = m_data + new_capacity;
        } else {
            auto* fresh = allocate_block(new_capacity);
#if ANKERL_UNORDERED_DENSE_HAS_EXCEPTIONS()
            try {
#endif
                move_elements(m_data, size(), fresh);
#if ANKERL_UNORDERED_DENSE_HAS_EXCEPTIONS()
            } catch (...) {
                std::free(fresh); // NOLINT(cppcoreguidelines-no-malloc,cppcoreguidelines-owning-memory,hicpp-no-malloc)
                throw;
            }
#endif
            adopt(fresh, new_capacity);
        }
    }

    static constexpr std::size_t max_stack_element_bytes = 256;

    // malloc'd room for one T, freed on every way out of the scope that holds it.
    class heap_element {
        void* m_ptr;

    public:
        heap_element()
            // NOLINTNEXTLINE(cppcoreguidelines-no-malloc,cppcoreguidelines-owning-memory,hicpp-no-malloc)
            : m_ptr(std::malloc(sizeof(T))) {
            if (m_ptr == nullptr) {
                on_error_out_of_memory();
            }
        }
        heap_element(heap_element const&) = delete;
        heap_element(heap_element&&) = delete;
        auto operator=(heap_element const&) -> heap_element& = delete;
        auto operator=(heap_element&&) -> heap_element& = delete;
        ~heap_element() {
            std::free(m_ptr); // NOLINT(cppcoreguidelines-no-malloc,cppcoreguidelines-owning-memory,hicpp-no-malloc)
        }
        [[nodiscard]] auto get() const noexcept -> void* {
            return m_ptr;
        }
    };

    // As grow_relocating, for a T that is moved in without a throw. It is moved after the realloc, so it
    // is untouched when there is no memory, as with std::vector; merge() relies on that. It may be an
    // element of the block itself.
    auto grow_moving(std::size_t new_capacity, T& from) -> T& {
        auto const* const p = std::addressof(from);
        auto const is_inside = !std::less<T const*>{}(p, m_data) && std::less<T const*>{}(p, m_end);
        auto const idx = is_inside ? p - m_data : 0;
        reallocate(new_capacity);
        // NOLINTNEXTLINE(cppcoreguidelines-owning-memory) -- placement new; the block owns it
        auto* const added = ::new (static_cast<void*>(m_end)) T(std::move(is_inside ? m_data[idx] : from));
        ++m_end;
        return *added;
    }

    // realloc frees the old block, and an argument may refer into it (v.emplace_back(v[0])), so the
    // element is made in storage first. It is then relocated into the block by its bytes, as realloc
    // relocates every other element, and not moved: a declared relocatable T's move constructor may
    // throw, and nothing after the realloc may, or a throw would leave the capacity changed.
    template <class... Args>
    auto grow_relocating(std::size_t new_capacity, void* storage, Args&&... args) -> T& {
        // NOLINTNEXTLINE(cppcoreguidelines-owning-memory) -- placement new; destroyed or relocated below
        auto* tmp = ::new (storage) T(std::forward<Args>(args)...);
#if ANKERL_UNORDERED_DENSE_HAS_EXCEPTIONS()
        try {
#endif
            reallocate(new_capacity);
#if ANKERL_UNORDERED_DENSE_HAS_EXCEPTIONS()
        } catch (...) {
            // std::vector does not touch a moved argument when it runs out of memory. Here one that is not
            // a T, or that can be neither moved nor assigned without a throw, is lost.
            if constexpr (std::is_same_v<void(Args && ...), void(T&&)> && std::is_nothrow_move_assignable_v<T>) {
                ((args = std::move(*tmp)), ...);
            }
            tmp->~T();
            throw;
        }
#endif
        std::memcpy(static_cast<void*>(m_end), static_cast<void const*>(tmp), sizeof(T));
        return *m_end++;
    }

    // Out of line: it runs once per doubling, and keeping it out keeps emplace_back small enough
    // to inline into the map's insert.
    template <class... Args>
    ANKERL_UNORDERED_DENSE_NOINLINE auto emplace_back_grow(Args&&... args) -> T& {
        auto const new_capacity = grown_capacity();
        if constexpr (is_trivially_relocatable_v<T> && std::is_same_v<void(Args && ...), void(T&&)> &&
                      std::is_nothrow_move_constructible_v<T>) {
            return grow_moving(new_capacity, args...);
        } else if constexpr (is_trivially_relocatable_v<T>) {
            // The new element needs storage of its own while the block moves (see
            // grow_relocating). On the stack only while it is small: std::vector builds it in the
            // new block, so a large T would otherwise overflow a stack that std::vector gets by on
            // (a thread's, a coroutine's). Above that, one malloc per growth, beside a realloc that
            // remaps or copies the whole block.
            if constexpr (sizeof(T) <= max_stack_element_bytes) {
                // A union and not `alignas(T) std::byte[sizeof(T)]`: with the byte array, gcc 16.2
                // at -O3 crashes (internal compiler error in assign_temp) on a realloc_map whose
                // mapped type is a std::unique_ptr, default-constructed into it by operator[].
                // https://gcc.gnu.org/bugzilla/show_bug.cgi?id=129338 (g++ 12 to 16 on the reduced
                // case, g++ 16 the first to reach it from std::unique_ptr).
                union stack_element {
                    stack_element() noexcept {}
                    stack_element(stack_element const&) = delete;
                    stack_element(stack_element&&) = delete;
                    auto operator=(stack_element const&) -> stack_element& = delete;
                    auto operator=(stack_element&&) -> stack_element& = delete;
                    ~stack_element() {}
                    T value;
                };
                auto storage = stack_element();
                return grow_relocating(new_capacity, std::addressof(storage.value), std::forward<Args>(args)...);
            } else {
                auto const storage = heap_element();
                return grow_relocating(new_capacity, storage.get(), std::forward<Args>(args)...);
            }
        } else {
            // std::vector's order: the new element first, while the old block and whatever the
            // arguments refer to still exist, then the old elements.
            auto* fresh = allocate_block(new_capacity);
            T* p = nullptr;
#if ANKERL_UNORDERED_DENSE_HAS_EXCEPTIONS()
            try {
#endif
                // NOLINTNEXTLINE(cppcoreguidelines-owning-memory) -- placement new; the block owns it
                p = ::new (static_cast<void*>(fresh + size())) T(std::forward<Args>(args)...);
#if ANKERL_UNORDERED_DENSE_HAS_EXCEPTIONS()
            } catch (...) {
                std::free(fresh); // NOLINT(cppcoreguidelines-no-malloc,cppcoreguidelines-owning-memory,hicpp-no-malloc)
                throw;
            }
            try {
#endif
                move_elements(m_data, size(), fresh);
#if ANKERL_UNORDERED_DENSE_HAS_EXCEPTIONS()
            } catch (...) {
                p->~T();
                std::free(fresh); // NOLINT(cppcoreguidelines-no-malloc,cppcoreguidelines-owning-memory,hicpp-no-malloc)
                throw;
            }
#endif
            adopt(fresh, new_capacity);
            ++m_end;
            return *p;
        }
    }

    // A forward range is copied in one go once the room is there, which is the path of the map's
    // copy and of a map built from a view; uninitialized_copy destroys what it made if a copy
    // throws, so the size stays as it was.
    template <class It>
    void append(It first, It last) {
        if constexpr (detail::is_forward_iterator_v<It>) {
            auto const n = static_cast<std::size_t>(std::distance(first, last));
            if (n > max_size() - size()) {
                on_error_length();
            }
            reserve(size() + n);
            m_end = std::uninitialized_copy(first, last, m_end);
        } else {
            for (; first != last; ++first) {
                emplace_back(*first);
            }
        }
    }
};

// The container itself is three pointers into its block and nothing points at it, so a
// realloc_vector of realloc_vectors (or a map whose values hold one) grows by realloc too.
template <class U>
struct is_trivially_relocatable<realloc_vector<U>> : std::true_type {};

// A map and a set whose values are in a realloc_vector: `map` with that container in the container
// slot, the way segmented_map is one with a segmented_vector. There is no segmented twin -- a
// segmented map never moves its values -- and no allocator slot, since the container cannot use one.
template <class Key, class T, class Hash = hash<Key>, class KeyEqual = std::equal_to<Key>, class Bucket = bucket_type::group>
using realloc_map = map<Key, T, Hash, KeyEqual, realloc_vector<std::pair<Key, T>>, Bucket>;

template <class Key, class Hash = hash<Key>, class KeyEqual = std::equal_to<Key>, class Bucket = bucket_type::group>
using realloc_set = set<Key, Hash, KeyEqual, realloc_vector<Key>, Bucket>;

} // namespace ANKERL_UNORDERED_DENSE_NAMESPACE
} // namespace ankerl::unordered_dense

#endif
