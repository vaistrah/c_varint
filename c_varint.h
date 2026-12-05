#pragma once

// ---------------------------------------------------------------------------
// Implementation selection
//
// Implementations are chosen at compile time; there is no runtime dispatch.
// Every implementation is exported under its own name, and the caller picks
// the one that suits the CPU it will run on:
//
//   decode_varint_uint{32,64}_bmi1_bmi2_v1   BMI1 + BMI2 (tzcnt + pext)
//   decode_varint_uint{32,64}_bmi1_v1        BMI1 (tzcnt + bitwise gather)
//   decode_varint_uint32_ssse3_bmi1_v1       SSSE3 + BMI1 (pshufb/pmaddubsw
//                                            + tzcnt)
//   decode_varint_loop_v{1,2}                portable loop
//
// An instruction-set path is compiled out by a macro, which also removes its
// declarations from this header:
//
//   _C_VARINT_DISABLE_BMI2  removes every BMI2 (pext) implementation.
//   _C_VARINT_DISABLE_BMI1  removes every BMI1 (tzcnt) implementation, and
//                           so also BMI1 + BMI2 and SSSE3 + BMI1, which
//                           need tzcnt.
//   _C_VARINT_DISABLE_SSSE3 removes every SSSE3 implementation.
//
// The CMake build sets these from the build host's CPU and records them in
// the generated c_varint_config.h. Without CMake, pass them with -D. The
// _C_VARINT_HAVE_* macros below say which paths are available.
//
// decode_varint_uint32/uint64 and raw_bytes_to_u32/u64 are compile-time
// aliases for the best implementation compiled in.
//
// A new ISA path (e.g. AVX2) gets its own _C_VARINT_DISABLE_<ISA> and
// _C_VARINT_HAVE_<ISA> macros.
// ---------------------------------------------------------------------------

#if defined(__has_include)
#if __has_include("c_varint_config.h")
#include "c_varint_config.h"
#endif
#endif

#include <stdint.h>

#if !defined(_C_VARINT_DISABLE_BMI1)
#define _C_VARINT_HAVE_BMI1 1
#endif
#if !defined(_C_VARINT_DISABLE_BMI2)
#define _C_VARINT_HAVE_BMI2 1
#endif
#if !defined(_C_VARINT_DISABLE_SSSE3)
#define _C_VARINT_HAVE_SSSE3 1
#endif
#if defined(_C_VARINT_HAVE_BMI1) && defined(_C_VARINT_HAVE_BMI2)
#define _C_VARINT_HAVE_BMI1_BMI2 1
#endif
#if defined(_C_VARINT_HAVE_SSSE3) && defined(_C_VARINT_HAVE_BMI1)
#define _C_VARINT_HAVE_SSSE3_BMI1 1
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
  uint64_t value;
  uint8_t length;
} retval_t;

// ---------------------------------------------------------------------------
// Zigzag
// ---------------------------------------------------------------------------
int64_t zigzag_decode(uint64_t value);
int32_t decode_zigzag_int(uint32_t a);
uint32_t encode_zigzag_int(int32_t a);
int64_t decode_zigzag_long(uint64_t a);
uint64_t encode_zigzag_long(int64_t a);

// ---------------------------------------------------------------------------
// Portable implementations (always available)
// ---------------------------------------------------------------------------

// Read at most 10 bytes from buffer.
retval_t decode_varint_loop_v1(const uint8_t *buffer);
retval_t decode_varint_loop_v2(const uint8_t *buffer);

// Writes up to 10 bytes to out.
uint8_t encode_varint_loop_v1(uint64_t value, uint8_t *out, uint8_t *len);

// Gather the low 7 bits of each byte of `a` (and of `b`'s first 9 bits for
// the u64 form) into a contiguous integer.
uint32_t raw_bytes_to_u32_bitwise_v1(uint64_t a);
uint64_t raw_bytes_to_u64_bitwise_v1(uint64_t a, uint64_t b);

// ---------------------------------------------------------------------------
// BMI2 implementations
// ---------------------------------------------------------------------------
#if defined(_C_VARINT_HAVE_BMI2)
uint32_t raw_bytes_to_u32_bmi2_v1(uint64_t a);
uint64_t raw_bytes_to_u64_bmi2_v1(uint64_t a, uint64_t b);
#endif

// ---------------------------------------------------------------------------
// BMI1 implementations
// ---------------------------------------------------------------------------
#if defined(_C_VARINT_HAVE_BMI1)
// Always reads 8 bytes from buffer.
uint64_t bytecnt_uint32_bmi1_v1(const uint8_t *buffer);
// Always reads 8 bytes from buffer.
retval_t decode_varint_uint32_bmi1_v1(const uint8_t *buffer);
// Always reads 16 bytes from buffer.
retval_t decode_varint_uint64_bmi1_v1(const uint8_t *buffer);
#endif

// ---------------------------------------------------------------------------
// BMI1 + BMI2 implementations
// ---------------------------------------------------------------------------
#if defined(_C_VARINT_HAVE_BMI1_BMI2)
// Always reads 8 bytes from buffer.
retval_t decode_varint_uint32_bmi1_bmi2_v1(const uint8_t *buffer);
// Always reads 16 bytes from buffer.
retval_t decode_varint_uint64_bmi1_bmi2_v1(const uint8_t *buffer);
#endif

// ---------------------------------------------------------------------------
// SSSE3 + BMI1 implementations
// ---------------------------------------------------------------------------
#if defined(_C_VARINT_HAVE_SSSE3_BMI1)
// Always reads 16 bytes from buffer.
retval_t decode_varint_uint32_ssse3_bmi1_v1(const uint8_t *buffer);
#endif

// ---------------------------------------------------------------------------
// Compile-time aliases: the best implementation compiled in.
// The uint32 decoder reads 8 bytes and the uint64 decoder 16 bytes from
// buffer, unless only the portable loop is available.
// ---------------------------------------------------------------------------
static inline retval_t decode_varint_uint32(const uint8_t *buffer) {
#if defined(_C_VARINT_HAVE_BMI1_BMI2)
  return decode_varint_uint32_bmi1_bmi2_v1(buffer);
#elif defined(_C_VARINT_HAVE_BMI1)
  return decode_varint_uint32_bmi1_v1(buffer);
#else
  return decode_varint_loop_v1(buffer);
#endif
}

static inline retval_t decode_varint_uint64(const uint8_t *buffer) {
#if defined(_C_VARINT_HAVE_BMI1_BMI2)
  return decode_varint_uint64_bmi1_bmi2_v1(buffer);
#elif defined(_C_VARINT_HAVE_BMI1)
  return decode_varint_uint64_bmi1_v1(buffer);
#else
  return decode_varint_loop_v1(buffer);
#endif
}

static inline uint32_t raw_bytes_to_u32(uint64_t a) {
#if defined(_C_VARINT_HAVE_BMI2)
  return raw_bytes_to_u32_bmi2_v1(a);
#else
  return raw_bytes_to_u32_bitwise_v1(a);
#endif
}

static inline uint64_t raw_bytes_to_u64(uint64_t a, uint64_t b) {
#if defined(_C_VARINT_HAVE_BMI2)
  return raw_bytes_to_u64_bmi2_v1(a, b);
#else
  return raw_bytes_to_u64_bitwise_v1(a, b);
#endif
}

#ifdef __cplusplus
}
#endif
