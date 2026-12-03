# c_varint

Fast varint (LEB128 / protobuf-style) and zigzag encoding/decoding in C.
Decoders pick the best implementation for the CPU at load time through GNU
`ifunc`: BMI1+BMI2, then BMI1 only, then a portable loop.

This is inspired by: https://github.com/as-com/varint-simd

## Requirements

- CMake ≥ 3.30
- GCC or Clang with C23 support
- Linux (or another ELF platform with `ifunc`) on x86-64

## Build

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

### Options

| Option                 | Default                  | Description                                   |
|------------------------|--------------------------|-----------------------------------------------|
| `BUILD_SHARED_LIBS`    | `OFF`                    | `ON` builds `libc_varint.so`, `OFF` builds `libc_varint.a` |
| `C_VARINT_BUILD_TESTS` | `ON` (top-level project) | Builds the test suite in `tests/`             |
| `C_VARINT_INSTALL`     | `ON` (top-level project) | Generates install rules                       |

When c_varint is pulled in with `add_subdirectory` or `FetchContent`, tests
and install rules are off by default.

Examples:

```sh
# Shared library, no tests
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=ON -DC_VARINT_BUILD_TESTS=OFF
```

## Test

```sh
ctest --test-dir build --output-on-failure
```

The tests check the public API and every internal decoder variant. They skip
the BMI1/BMI2 variants when the CPU doesn't support those instructions.

## Install

```sh
cmake --install build                          # into CMAKE_INSTALL_PREFIX (default /usr/local)
cmake --install build --prefix "$HOME/.local"  # or into a prefix of your choice
```

This installs:

- `lib/libc_varint.a`, or `lib/libc_varint.so*` when built shared
- `include/c_varint.h`
- `lib/cmake/c_varint/` (CMake package config for `find_package`)
- `lib/pkgconfig/c_varint.pc`

## Usage

### CMake, installed package

```cmake
find_package(c_varint 0.1 REQUIRED)
target_link_libraries(app PRIVATE c_varint::c_varint)
```

If you installed to a non-standard prefix, pass `-DCMAKE_PREFIX_PATH=<prefix>`.

### CMake, vendored or FetchContent

```cmake
include(FetchContent)
FetchContent_Declare(c_varint GIT_REPOSITORY <url> GIT_TAG <tag>)
FetchContent_MakeAvailable(c_varint)
target_link_libraries(app PRIVATE c_varint::c_varint)
```

(or `add_subdirectory(path/to/c_varint)`).

### pkg-config

```sh
cc main.c $(pkg-config --cflags --libs c_varint)
```

### Example

```c
#include <c_varint.h>

// The fast paths read 8 bytes (uint32) or 16 bytes (uint64) from the buffer,
// so make sure that many bytes are readable.
uint8_t buf[16] = {0xac, 0x02};
retval_t r = decode_varint_uint64(buf); // r.value == 300, r.length == 2
```
