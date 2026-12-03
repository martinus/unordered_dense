# Using an installed unordered_dense from CMake

A small example program. Install it first, as described in the main [README](../README.md#installation).

Installed system wide, in the default location:

```sh
mkdir build && cd build
cmake ..
cmake --build .
```

Installed into a prefix of your own, e.g. `${HOME}/unordered_dense_install`:

```sh
mkdir build && cd build
cmake -DCMAKE_PREFIX_PATH:PATH=${HOME}/unordered_dense_install ..
cmake --build .
```
