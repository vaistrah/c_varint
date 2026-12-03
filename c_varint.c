#include "c_varint.h"
#include <immintrin.h>
#include <stdint.h>
#include <sys/cdefs.h>

// ---------------------------------------------------------------------------
// Implementation selection
//
// Each public decoder is a GNU ifunc. Its resolver picks the first available
// implementation in this order:
//
//   1. BMI1 + BMI2   (decode_varint_*_bmi1_bmi2_v1, pext-based gather)
//   2. BMI1          (decode_varint_*_bmi1_v1, tzcnt + bitwise gather)
//   3. portable loop (decode_varint_loop_v1)
//
// An instruction-set path can be removed at compile time. The resolver then
// falls through to the next entry:
//
//   _C_VARINT_DISABLE_BMI2  removes every BMI2 (pext) implementation.
//   _C_VARINT_DISABLE_BMI1  removes every BMI1 (tzcnt) implementation, and
//                           so also BMI1 + BMI2, which needs tzcnt.
//
// A new ISA path (e.g. AVX2) must get its own _C_VARINT_DISABLE_<ISA> macro
// and wrap both its implementations and its resolver branches in
// #if !defined(_C_VARINT_DISABLE_<ISA>).
//
// GLIBC_TUNABLES (glibc.cpu.hwcaps=-BMI2, ...) does NOT affect this
// dispatch: the resolvers use __builtin_cpu_supports, which runs CPUID
// itself.
// ---------------------------------------------------------------------------

int64_t zigzag_decode(uint64_t value) {
  return (int64_t)(value >> 1) ^ -(int64_t)(value & 1);
}

int32_t decode_zigzag_int(const uint32_t a) {
  return (int32_t)((a >> 1) ^ (uint32_t)(-(int32_t)(a & 1)));
}

uint32_t encode_zigzag_int(const int32_t a) {
  return ((uint32_t)(a) << 1) ^ (uint32_t)(a >> 31);
}

int64_t decode_zigzag_long(const uint64_t a) {
  return (int64_t)((a >> 1) ^ (uint64_t)(-(int64_t)(a & 1ull)));
}

uint64_t encode_zigzag_long(const int64_t a) {
  return ((uint64_t)(a) << 1) ^ (uint64_t)(a >> 63);
}

retval_t decode_varint_loop_v1(const uint8_t *const buffer) {
  uint64_t result = 0;
  for (unsigned i = 0; i < 10; ++i) {
    const uint8_t byte = buffer[i];
    result |= (uint64_t)(byte & 0x7F) << (7 * i); // shift <= 63
    if (!(byte & 0x80))
      return (retval_t){.value = result, .length = i + 1};
  }
  return (retval_t){.value = 0, .length = 11};
}

retval_t decode_varint_loop_v2(const uint8_t *const buffer) {
  uint64_t result = 0;
  unsigned i = 0;
  uint8_t byte = 0;
  do {
    byte = buffer[i];
    result |= (uint64_t)(byte & 0x7F) << (7 * i); // shift <= 63
  } while ((byte & 0x80) && (++i < 10));

  return (retval_t){.value = result, .length = i + 1};
}

uint8_t encode_varint_loop_v1(uint64_t value, uint8_t *const out,
                              uint8_t *len) {
  uint8_t n = 0;
  while (value >= 0x80) {
    out[n++] = (uint8_t)(value | 0x80);
    value >>= 7;
  }
  out[n++] = (uint8_t)(value);
  *len = n;
  return n;
}

uint64_t gather7_swar(uint64_t a) {
  a &= 0x7f7f7f7f7f7f7f7full;
  a = ((a & 0x7f007f007f007f00ull) >> 1) | (a & 0x007f007f007f007full);
  a = ((a & 0x3fff00003fff0000ull) >> 2) | (a & 0x00003fff00003fffull);
  a = ((a & 0x0fffffff00000000ull) >> 4) | (a & 0x000000000fffffffull);
  return a;
}

#if !defined(_C_VARINT_DISABLE_BMI2)
__attribute__((target("bmi2"))) static inline uint32_t
raw_bytes_to_u32_bmi2_v1(uint64_t a) {
  return (uint32_t)_pext_u64(a, 0x0000000f7f7f7f7f);
}
#endif

static inline uint32_t raw_bytes_to_u32_bitwise_v1(uint64_t a) {
  return (uint32_t)gather7_swar(a);
}

static typeof(raw_bytes_to_u32_bitwise_v1) *raw_bytes_to_u32_resolver(void) {
  __builtin_cpu_init();
#if !defined(_C_VARINT_DISABLE_BMI2)
  if (__builtin_cpu_supports("bmi2")) {
    return raw_bytes_to_u32_bmi2_v1;
  }
#endif
  return raw_bytes_to_u32_bitwise_v1;
}

uint32_t raw_bytes_to_u32(uint64_t a)
    __attribute__((ifunc("raw_bytes_to_u32_resolver")));

#if !defined(_C_VARINT_DISABLE_BMI2)
__attribute__((target("bmi2"))) static inline uint64_t
raw_bytes_to_u64_bmi2_v1(uint64_t a, uint64_t b) {
  return (_pext_u64(a, 0x7f7f7f7f7f7f7f7f)) |
         ((_pext_u64(b, 0x000000000000017f)) << 56);
}
#endif

static inline uint64_t raw_bytes_to_u64_bitwise_v1(uint64_t a, uint64_t b) {
  return gather7_swar(a) | ((b & 0x7f) << 56) | ((b & 0x100) << 55);
}

static typeof(raw_bytes_to_u64_bitwise_v1) *raw_bytes_to_u64_resolver(void) {
  __builtin_cpu_init();
#if !defined(_C_VARINT_DISABLE_BMI2)
  if (__builtin_cpu_supports("bmi2")) {
    return raw_bytes_to_u64_bmi2_v1;
  }
#endif
  return raw_bytes_to_u64_bitwise_v1;
}

uint64_t raw_bytes_to_u64(uint64_t a, uint64_t b)
    __attribute__((ifunc("raw_bytes_to_u64_resolver")));

#if !defined(_C_VARINT_DISABLE_BMI1)
__attribute__((target("bmi"))) uint64_t
bytecnt_uint32_bmi1_v1(uint8_t const *const buffer) {
  const uint64_t byts = *(uint64_t *)(buffer);
  uint64_t msb_inv = (~byts) & (~0x7f7f7f7f7f7f7f7f);

  uint64_t len_bits = _tzcnt_u64(msb_inv) + 1;

  return len_bits / 8;
}
#endif

#if !defined(_C_VARINT_DISABLE_BMI1) && !defined(_C_VARINT_DISABLE_BMI2)
__attribute__((target("bmi,bmi2"))) retval_t
decode_varint_uint32_bmi1_bmi2_v1(uint8_t const *const buffer) {
  const uint64_t byts = *(uint64_t *)(buffer);
  uint64_t msb_inv = (~byts) & (~0x7f7f7f7f7f7f7f7f);

  uint64_t len_bits = _tzcnt_u64(msb_inv) + 1;
  uint64_t num = byts & (msb_inv ^ (msb_inv - 1));

  return (retval_t){.value = raw_bytes_to_u32(num), .length = len_bits / 8};
}

__attribute__((target("bmi,bmi2"))) retval_t
decode_varint_uint64_bmi1_bmi2_v1(uint8_t const *const buffer) {
  const uint64_t byts0 = *(uint64_t *)(buffer);
  const uint64_t byts1 = *(uint64_t *)(buffer + 8);
  uint64_t msb_inv0 = (~byts0) & (~0x7f7f7f7f7f7f7f7f);
  uint64_t msb_inv1 = (~byts1) & (~0x7f7f7f7f7f7f7f7f);

  // All ones if the varint continues into the second word. A mask, not a
  // multiply: imul would put 3 cycles on the dependency chain.
  const uint64_t second = -(uint64_t)(msb_inv0 == 0);
  uint64_t len_bits0 = _tzcnt_u64(msb_inv0) + (msb_inv0 != 0);
  uint64_t len_bits1 = (_tzcnt_u64(msb_inv1) + 1) & second;
  uint64_t num0 = byts0 & (msb_inv0 ^ (msb_inv0 - 1));
  uint64_t num1 = byts1 & (msb_inv1 ^ (msb_inv1 - 1)) & second;

  return (retval_t){.value = raw_bytes_to_u64(num0, num1),
                    .length = (len_bits0 + len_bits1) / 8};
}
#endif

#if !defined(_C_VARINT_DISABLE_BMI1)
__attribute__((target("bmi"))) retval_t
decode_varint_uint32_bmi1_v1(uint8_t const *const buffer) {
  const uint64_t byts = *(uint64_t *)(buffer);
  uint64_t msb_inv = (~byts) & (~0x7f7f7f7f7f7f7f7f);

  uint64_t len_bits = _tzcnt_u64(msb_inv) + 1;
  uint64_t num = byts & (msb_inv ^ (msb_inv - 1));

  return (retval_t){.value = raw_bytes_to_u32(num), .length = len_bits / 8};
}

__attribute__((target("bmi"))) retval_t
decode_varint_uint64_bmi1_v1(uint8_t const *const buffer) {
  const uint64_t byts0 = *(uint64_t *)(buffer);
  const uint64_t byts1 = *(uint64_t *)(buffer + 8);
  uint64_t msb_inv0 = (~byts0) & (~0x7f7f7f7f7f7f7f7f);
  uint64_t msb_inv1 = (~byts1) & (~0x7f7f7f7f7f7f7f7f);

  // All ones if the varint continues into the second word. A mask, not a
  // multiply: imul would put 3 cycles on the dependency chain.
  const uint64_t second = -(uint64_t)(msb_inv0 == 0);
  uint64_t len_bits0 = _tzcnt_u64(msb_inv0) + (msb_inv0 != 0);
  uint64_t len_bits1 = (_tzcnt_u64(msb_inv1) + 1) & second;
  uint64_t num0 = byts0 & (msb_inv0 ^ (msb_inv0 - 1));
  uint64_t num1 = byts1 & (msb_inv1 ^ (msb_inv1 - 1)) & second;

  return (retval_t){.value = raw_bytes_to_u64(num0, num1),
                    .length = (len_bits0 + len_bits1) / 8};
}
#endif

static typeof(decode_varint_loop_v1) *decode_varint_uint32_resolver(void) {
  __builtin_cpu_init();
#if !defined(_C_VARINT_DISABLE_BMI1)
#if !defined(_C_VARINT_DISABLE_BMI2)
  if (__builtin_cpu_supports("bmi") && __builtin_cpu_supports("bmi2")) {
    return decode_varint_uint32_bmi1_bmi2_v1;
  }
#endif
  if (__builtin_cpu_supports("bmi")) {
    return decode_varint_uint32_bmi1_v1;
  }
#endif
  return decode_varint_loop_v1;
}

static typeof(decode_varint_loop_v1) *decode_varint_uint64_resolver(void) {
  __builtin_cpu_init();
#if !defined(_C_VARINT_DISABLE_BMI1)
#if !defined(_C_VARINT_DISABLE_BMI2)
  if (__builtin_cpu_supports("bmi") && __builtin_cpu_supports("bmi2")) {
    return decode_varint_uint64_bmi1_bmi2_v1;
  }
#endif
  if (__builtin_cpu_supports("bmi")) {
    return decode_varint_uint64_bmi1_v1;
  }
#endif
  return decode_varint_loop_v1;
}

retval_t decode_varint_uint32(const uint8_t *const buffer)
    __attribute__((ifunc("decode_varint_uint32_resolver")));
retval_t decode_varint_uint64(const uint8_t *const buffer)
    __attribute__((ifunc("decode_varint_uint64_resolver")));
