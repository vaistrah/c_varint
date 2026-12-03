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
| `C_VARINT_BUILD_BENCHMARKS` | `OFF`               | Builds `bench/bench_c_varint`                 |
| `C_VARINT_DISABLE_BMI2` | `OFF`                   | Defines `_C_VARINT_DISABLE_BMI2`: removes the BMI2 (`pext`) code |
| `C_VARINT_DISABLE_BMI1` | `OFF`                   | Defines `_C_VARINT_DISABLE_BMI1`: removes the BMI1 code, and with it BMI1+BMI2 |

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

## Selecting implementations

Each decoder is a GNU `ifunc`. Its resolver picks the first implementation
that the CPU supports and that was compiled in:

1. BMI1 + BMI2
2. BMI1
3. portable loop

`-D_C_VARINT_DISABLE_BMI2` and `-D_C_VARINT_DISABLE_BMI1` remove an
instruction-set path at compile time, and the resolver then falls through to
the next one. The `C_VARINT_DISABLE_*` CMake options set these macros as
PUBLIC compile definitions, so code that links the library sees the same
configuration. A future ISA path (e.g. AVX2) will get its own
`_C_VARINT_DISABLE_<ISA>` macro.

`GLIBC_TUNABLES` (e.g. `glibc.cpu.hwcaps=-BMI2`) does **not** change which
decoder runs. The resolvers use `__builtin_cpu_supports`, which runs CPUID
itself. glibc's own `CPU_FEATURE_ACTIVE` does respect the tunable:

```
$ ./probe                                              # no tunable
builtin: bmi=1 bmi2=1 | glibc active: bmi1=1 bmi2=1
$ GLIBC_TUNABLES=glibc.cpu.hwcaps=-BMI1,-BMI2 ./probe
builtin: bmi=1 bmi2=1 | glibc active: bmi1=0 bmi2=0
```

## Benchmarks

```sh
bench/run_benchmarks.sh            # 1,000,000 varints, 20 timed passes each
bench/run_benchmarks.sh -n 100000 -r 5
```

The script builds three configurations under `build-bench/`: `default`,
`no-bmi2` and `no-bmi1`. It runs each one with `GLIBC_TUNABLES` unset,
`glibc.cpu.hwcaps=-BMI2` and `glibc.cpu.hwcaps=-BMI1,-BMI2`, pinned to one
CPU with `taskset` when that is available. The combined table goes to
stdout and to `build-bench/results.txt`.

Each run encodes the varints into one buffer and decodes it front to back,
moving forward by each result's `length`. It times the public ifunc (the
column shows what it resolved to) and every compiled-in variant directly. A
checksum verifies every pass. Data sets:

| Data set    | Encoded length                        |
|-------------|---------------------------------------|
| `u64-mixed` | uniform over 1..10 bytes (`uint64`)   |
| `u32-mixed` | uniform over 1..5 bytes (`uint32`)    |
| `1-byte`    | values < 128                          |
| `max-len`   | 10 bytes each                         |

To run one build by hand:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DC_VARINT_BUILD_BENCHMARKS=ON
cmake --build build
build/bench/bench_c_varint -H -n 1000000 -r 20
```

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
