#include "c_varint.h"
#include <immintrin.h>
#include <stdint.h>

// Implementation selection is compile-time only; see c_varint.h. Each ISA
// path is wrapped in #if !defined(_C_VARINT_DISABLE_<ISA>), and its functions
// carry __attribute__((target(...))) so the library builds without -march.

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

// ---------------------------------------------------------------------------
// raw_bytes_to_*: gather the 7-bit payloads of a masked varint.
// ---------------------------------------------------------------------------

static inline uint64_t gather7_swar(uint64_t a) {
  a &= 0x7f7f7f7f7f7f7f7full;
  a = ((a & 0x7f007f007f007f00ull) >> 1) | (a & 0x007f007f007f007full);
  a = ((a & 0x3fff00003fff0000ull) >> 2) | (a & 0x00003fff00003fffull);
  a = ((a & 0x0fffffff00000000ull) >> 4) | (a & 0x000000000fffffffull);
  return a;
}

static inline uint32_t raw_u32_bitwise(uint64_t a) {
  return (uint32_t)gather7_swar(a);
}

static inline uint64_t raw_u64_bitwise(uint64_t a, uint64_t b) {
  return gather7_swar(a) | ((b & 0x7f) << 56) | ((b & 0x100) << 55);
}

uint32_t raw_bytes_to_u32_bitwise_v1(uint64_t a) { return raw_u32_bitwise(a); }

uint64_t raw_bytes_to_u64_bitwise_v1(uint64_t a, uint64_t b) {
  return raw_u64_bitwise(a, b);
}

#if !defined(_C_VARINT_DISABLE_BMI2)
__attribute__((target("bmi2"))) static inline uint32_t
raw_u32_bmi2(uint64_t a) {
  return (uint32_t)_pext_u64(a, 0x0000000f7f7f7f7f);
}

__attribute__((target("bmi2"))) static inline uint64_t
raw_u64_bmi2(uint64_t a, uint64_t b) {
  return (_pext_u64(a, 0x7f7f7f7f7f7f7f7f)) |
         ((_pext_u64(b, 0x000000000000017f)) << 56);
}

__attribute__((target("bmi2"))) uint32_t raw_bytes_to_u32_bmi2_v1(uint64_t a) {
  return raw_u32_bmi2(a);
}

__attribute__((target("bmi2"))) uint64_t
raw_bytes_to_u64_bmi2_v1(uint64_t a, uint64_t b) {
  return raw_u64_bmi2(a, b);
}
#endif

// ---------------------------------------------------------------------------
// Decoders
// ---------------------------------------------------------------------------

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

  return (retval_t){.value = raw_u32_bmi2(num), .length = len_bits / 8};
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

  return (retval_t){.value = raw_u64_bmi2(num0, num1),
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

  return (retval_t){.value = raw_u32_bitwise(num), .length = len_bits / 8};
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

  return (retval_t){.value = raw_u64_bitwise(num0, num1),
                    .length = (len_bits0 + len_bits1) / 8};
}
#endif
