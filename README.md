# c_varint

Fast varint (LEB128 / protobuf-style) and zigzag encoding/decoding in C.
Implementations are selected at compile time: CMake detects the build host's
CPU features and compiles in the BMI1+BMI2, BMI1, SSSE3+BMI1 and
portable-loop decoders it supports. Each one is callable by name, and you pick the one that fits.

This is inspired by: https://github.com/as-com/varint-simd

## Requirements

- CMake ≥ 3.30
- GCC or Clang with C23 support
- x86-64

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
| `C_VARINT_DISABLE_BMI2` | auto: `ON` if the CPU lacks BMI2 | Defines `_C_VARINT_DISABLE_BMI2`: removes the BMI2 (`pext`) code |
| `C_VARINT_DISABLE_BMI1` | auto: `ON` if the CPU lacks BMI1 | Defines `_C_VARINT_DISABLE_BMI1`: removes the BMI1 code, and with it BMI1+BMI2 and SSSE3+BMI1 |
| `C_VARINT_DISABLE_SSSE3` | auto: `ON` if the CPU lacks SSSE3 | Defines `_C_VARINT_DISABLE_SSSE3`: removes the SSSE3 (`pshufb`) code |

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

The tests check the aliases and every implementation compiled into the
build. Paths removed by `_C_VARINT_DISABLE_*` are reported as skipped.

## Selecting implementations

There is no runtime dispatch. When you configure the project, CMake runs a
small probe (`__builtin_cpu_supports`) on the build host and sets the
`C_VARINT_DISABLE_*` options' defaults from it: a path the CPU lacks is
compiled out. The probe cannot run when cross-compiling, so then all ISA
paths are off by default. Any option can be set explicitly; enabling a path the
build host lacks only prints a warning, because the library may be meant for
another machine.

The result is written to a generated `c_varint_config.h` (as
`_C_VARINT_DISABLE_BMI1` / `_C_VARINT_DISABLE_BMI2` /
`_C_VARINT_DISABLE_SSSE3`), which `c_varint.h`
includes and which is installed next to it. Code that uses the library
therefore sees the same configuration. Without CMake, pass the macros with
`-D` when you compile the library and your code.

`c_varint.h` declares only the implementations that were compiled in, and
defines `_C_VARINT_HAVE_BMI1`, `_C_VARINT_HAVE_BMI2`, `_C_VARINT_HAVE_SSSE3`,
`_C_VARINT_HAVE_BMI1_BMI2` and `_C_VARINT_HAVE_SSSE3_BMI1` to match:

| Function                                    | Needs        | Reads        |
|---------------------------------------------|--------------|--------------|
| `decode_varint_uint32_bmi1_bmi2_v1`         | BMI1 + BMI2  | 8 bytes      |
| `decode_varint_uint64_bmi1_bmi2_v1`         | BMI1 + BMI2  | 16 bytes     |
| `decode_varint_uint32_bmi1_v1`              | BMI1         | 8 bytes      |
| `decode_varint_uint64_bmi1_v1`              | BMI1         | 16 bytes     |
| `decode_varint_uint32_ssse3_bmi1_v1`        | SSSE3 + BMI1 | 16 bytes     |
| `decode_varint_loop_v1`, `_loop_v2`         | –            | ≤ 10 bytes   |
| `raw_bytes_to_u32_bmi2_v1`, `_u64_bmi2_v1`  | BMI2         | –            |
| `raw_bytes_to_u32_bitwise_v1`, `_u64_bitwise_v1` | –       | –            |

`decode_varint_uint32`, `decode_varint_uint64`, `raw_bytes_to_u32` and
`raw_bytes_to_u64` are `static inline` aliases for the best implementation
compiled in (BMI1+BMI2, then BMI1, then the loop). Calling a BMI or SSSE3
function on a CPU without that instruction set is undefined (typically `SIGILL`), so it
is up to you to pick an implementation that matches the machine the code
runs on. A future ISA path (e.g. AVX2) will get its own
`_C_VARINT_DISABLE_<ISA>` / `_C_VARINT_HAVE_<ISA>` macros.

## Benchmarks

```sh
bench/run_benchmarks.sh            # 1,000,000 varints, 100 timed passes each
bench/run_benchmarks.sh -n 100000 -r 5
bench/run_benchmarks.sh -c 3       # pin to CPU 3
```

The script builds one Release configuration under `build-bench/` with every
implementation the CPU supports (CMake's auto-detection) and runs it once.
The benchmark pins itself to one CPU (Linux only): by default the
highest-numbered CPU it may run on, or the one given with `-c N`; `-c none`
turns pinning off. The CPU used is printed in the header on stderr. Since every
compiled-in implementation is timed directly, there is no need for separate
`C_VARINT_DISABLE_*` builds. The tables (one per data set) go to stdout and to
`build-bench/results.txt`.

Each run encodes the varints into one buffer and decodes it front to back,
moving forward by each result's `length`. It times the `decode_varint_uint32/64`
alias (the column shows which implementation it calls) and every
compiled-in implementation directly. A
checksum verifies every pass. Each row reports the mean, sample standard
deviation, p95 and p99 of the per-pass time in ns per varint (nearest-rank
percentiles over the timed passes; 3 warm-up passes are excluded), and
throughput computed from the mean. Data sets:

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
build/bench/bench_c_varint -n 1000000 -r 100   # add -c N to choose the CPU
```

## Install

```sh
cmake --install build                          # into CMAKE_INSTALL_PREFIX (default /usr/local)
cmake --install build --prefix "$HOME/.local"  # or into a prefix of your choice
```

This installs:

- `lib/libc_varint.a`, or `lib/libc_varint.so*` when built shared
- `include/c_varint.h` and `include/c_varint_config.h` (this build's configuration)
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

// The fast paths read 8 or 16 bytes from the buffer (see the table above),
// so make sure 16 bytes are readable.
uint8_t buf[16] = {0xac, 0x02};
retval_t r = decode_varint_uint64(buf); // best compiled-in implementation
                                        // r.value == 300, r.length == 2

#if defined(_C_VARINT_HAVE_BMI1)
r = decode_varint_uint64_bmi1_v1(buf);  // or name one explicitly
#endif
```
