[![Release](https://img.shields.io/github/release/martinus/unordered_dense.svg)](https://github.com/martinus/unordered_dense/releases)
[![GitHub license](https://img.shields.io/badge/license-MIT-blue.svg)](https://raw.githubusercontent.com/martinus/unordered_dense/main/LICENSE)
[![meson_build_test](https://github.com/martinus/unordered_dense/actions/workflows/main.yml/badge.svg)](https://github.com/martinus/unordered_dense/actions)
[![CII Best Practices](https://bestpractices.coreinfrastructure.org/projects/6220/badge)](https://bestpractices.coreinfrastructure.org/projects/6220)
[![Sponsors](https://img.shields.io/github/sponsors/martinus?style=social)](https://github.com/sponsors/martinus)

# 🚀 ankerl::unordered_dense::{map, set}

A fast & densely stored hashmap and hashset for C++17 and later.

**README** · [Usage](doc/usage.md) · [Design](doc/design.md) · [Benchmarks](doc/benchmarks.md) · [Real world usage](doc/users.md)

`ankerl::unordered_dense::map` and `ankerl::unordered_dense::set` are (almost) drop-in replacements for `std::unordered_map` and `std::unordered_set`. All elements are stored in a plain `std::vector`, in insertion order, and a compact index finds them. Most of what makes the map fast, and most of what it costs, comes down to that.

A word count, with `map` in its default configuration:

```cpp
#include <ankerl/unordered_dense.h>

#include <iostream>
#include <string>

auto main() -> int {
    auto counts = ankerl::unordered_dense::map<std::string, int>();
    for (auto const* word : {"the", "quick", "brown", "fox", "the"}) {
        ++counts[word];
    }

    // iterating walks a std::vector, in insertion order
    for (auto const& [word, count] : counts) {
        std::cout << count << ' ' << word << '\n';
    }
}
```

## Why use it

* Fast iteration - a pass over the map is a pass over an array. That's 0.20 ns per element with `uint64_t` keys. The flat maps need 5x to 13x of that, `std::unordered_map` more than 100x.
* Fast with string keys - a map with a million `std::string` keys builds and destroys more than 2x faster than any flat map I have benchmarked. Most of that is the destructor: the strings are freed in the same order they were allocated.
* No tombstones - an erase does not leave a dead slot behind. So a table with lots of inserts and erases never needs a rehash to clean up.
* Low memory - the index needs 88 bytes per group of 16 slots. Peak memory is lower than every flat map in my benchmark, and about level with the node based maps.
* The values are a vector - `values()` gives you the `std::vector` itself, `extract()` moves it out and `replace()` moves one in. The debugger shows it like any other vector.
* Save and load - the index contains no pointers. You can write a map to disk and load it again without hashing a single key. `map_view` even reads it in place, e.g. from a memory mapped file.
* Allocators - full support for `std::allocator` and [polymorphic allocators](https://en.cppreference.com/w/cpp/memory/polymorphic_allocator), with `ankerl::unordered_dense::pmr` typedefs. There's also an optional huge page allocator.
* Portable - CI builds it with gcc 7 and clang 5 up to the latest compilers, MSVC, 32 bit, MinGW for Windows XP, `-fno-exceptions` and C++20 modules. It is also fuzzed and mutation tested.

70 open source projects that I know of use it, e.g. MySQL, Milvus, FEX and PrusaSlicer. MySQL uses it for the writeset history of its binary log, where it replaced a tree and needs about 60% less space. The full list is in [Real world usage](doc/users.md).

## Benchmarks

Obviously this is my own map's README, so the bias is where you'd expect it. Rows are sorted by the geometric mean of all five panels, and one of the five is `iterate`, which a dense map wins by 5.4x to 13x. That column decides most of the order on its own. Sorted by `find` instead, `unordered_dense` is seventh of fourteen.

Every map runs in the configuration you get by typing its type name, own hash included. Everything is relative to `ankerl::unordered_dense::map` 5.2.0, so 1.00 is level with it and 2.00 is twice the cost. Ryzen 9 7950X, clang 22.1.8, one binary per map, one million to two million entries. Raw numbers are in [doc/bench_readme.csv](doc/bench_readme.csv).

![benchmark results, uint64_t keys](doc/bench-readme-u64.svg)

![benchmark results, std::string keys](doc/bench-readme-str.svg)

In short: iteration is what the dense layout buys, and with `std::string` keys it builds and destroys 2.1x to 2.6x faster than any flat map. Integer `find` and `churn` are what that costs, 0.73 and 0.59 against `boost::unordered_flat_map`. A lookup has one more dependent load than in a flat map, and an erase has to look up two elements.

[doc/benchmarks.md](doc/benchmarks.md) has what each panel measures, all twelve configurations of `unordered_dense`, how the run was taken and what it does not say.

## Which one to use

There is no single best map, so `unordered_dense` comes in a few shapes. Each one is the same `map` with a different container or allocator plugged in. All the numbers are from [doc/benchmarks.md](doc/benchmarks.md) and [doc/usage.md](doc/usage.md).

* `map` if you don't know. Without huge pages, no other configuration beats it on find, churn or iteration by more than 2%.
* [`huge_page::map`](doc/usage.md#huge-pages) for tables of more than a few MB on Linux. It builds 1.7x faster with `uint64_t` keys and churns 1.25x faster. Needs `huge_page_allocator.h`.
* [`segmented_map`](doc/usage.md#segmented_map-and-segmented_set) if references must stay valid while inserting, or peak memory matters most, and iteration does not. With 28 bytes per `uint64_t` entry it has the lowest peak memory of any map in the benchmark.
* [`realloc_map`](doc/usage.md#realloc_map-and-realloc_set) if you can't `reserve()` up front and the values are trivially relocatable. It grows its block with `realloc`, and builds 72 byte pairs up to 2.4x faster with glibc. Needs `realloc_vector.h`.
* [`small_map`](doc/usage.md#small_map-and-small_set) if you have very many maps with only a few elements each. The first 4 (or any `N`) are inside the object and need no allocation. Up to that size it takes 0.24 to 0.40 of the time `map` takes, averaged over all operations, and 0.68 to 0.79 from 8 to 32 elements. It costs a larger object, and moving one moves its elements. Needs `small_map.h`.
* [`map_view`](doc/usage.md#loading-a-map-from-its-values-and-its-index) to read a saved map in place, e.g. from a memory mapped file. Nothing is copied. `mapped_view.h` does the mapping for you.
* `pmr::map` whenever you need it. It costs nothing measurable.
* [`bucket_type::group_big`](doc/usage.md#ankerlunordered_densebucket_typegroup_big) only for more than 2^32 elements.
* [Any other random access container](doc/usage.md#custom-container-types), e.g. `boost::interprocess::vector`.

Everything has a `set` too.

## What it costs

There's no free lunch, so there are a few disadvantages:

* Erase is relatively slow. It needs two lookups: one for the element to delete, and one for the last element, which is moved into the hole.
* No `const Key` in `std::pair<Key, Value>`.
* Iterators and references are not stable on insert or erase. `segmented_map` keeps references stable on insert, but not iterators.

## Installation

The map is header-only. Copy `include/ankerl/unordered_dense.h` and `include/ankerl/stl.h` into your project, keeping them in the same directory, and include `unordered_dense.h`. `stl.h` holds nothing but the standard includes, split out so that a build using `import std` can skip it. The other headers in `include/ankerl/` are optional, and nothing references them.

<details>
<summary>CMake</summary>

Clone the repository and run these commands in the cloned folder. The default installation location is `/usr/local`:

```sh
mkdir build && cd build
cmake ..
cmake --build . --target install
```

Set an install prefix if you do not want to install `unordered_dense` system wide, e.g. `cmake -DCMAKE_INSTALL_PREFIX:PATH=${HOME}/unordered_dense_install ..`. To use the installed library, add this to your project:

```cmake
find_package(unordered_dense CONFIG REQUIRED)
target_link_libraries(your_project_name unordered_dense::unordered_dense)
```

</details>

<details>
<summary>Meson</summary>

Put it into `subprojects/`, then:

```meson
unordered_dense_dep = dependency('unordered_dense', fallback: 'unordered_dense')
```

</details>

<details>
<summary>C++20 modules</summary>

Compile `src/ankerl.unordered_dense.cpp` and `import ankerl.unordered_dense;`. See [Modules](doc/usage.md#modules).

</details>

## Documentation

* [Usage](doc/usage.md) - the hash, the API a vector of values makes possible, and the shapes `map` and `set` can be asked to take.
* [Upgrading from 4.x](doc/upgrading-to-5.md) - what 5.0 broke, the four renames that fix most of it, and the two breaks that are not compile errors.
* [Design](doc/design.md) - how the index works: one 88 byte block per group of sixteen slots, the overflow counters that make tombstones unnecessary, and what an insert, a lookup and an erase do.
* [Benchmarks](doc/benchmarks.md) - the long version of the two graphs above.
* [Real world usage](doc/users.md) - the open source projects that use this map, from MySQL to PrusaSlicer.
* [scripts/ab](scripts/ab/README.md) - the measurement harnesses. Every result they have produced is written down in [notes/index-design.md](notes/index-design.md), the negative ones included.
