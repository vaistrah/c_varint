#include "c_varint.h"
#include <emmintrin.h>
#include <immintrin.h>
#include <pmmintrin.h>
#include <stdint.h>
#include <xmmintrin.h>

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

__attribute__((target("bmi2"))) uint64_t raw_bytes_to_u64_bmi2_v1(uint64_t a,
                                                                  uint64_t b) {
  return raw_u64_bmi2(a, b);
}
#endif

// ---------------------------------------------------------------------------
// Decoders
// ---------------------------------------------------------------------------

#if !defined(_C_VARINT_DISABLE_BMI1)
__attribute__((target("bmi")))
uint64_t bytecnt_uint32_bmi1_v1(uint8_t const *const buffer) {
  const uint64_t byts = *(uint64_t *)(buffer);
  uint64_t msb_inv = (~byts) & (~0x7f7f7f7f7f7f7f7f);

  uint64_t len_bits = _tzcnt_u64(msb_inv) + 1;

  return len_bits / 8;
}
#endif

#if !defined(_C_VARINT_DISABLE_BMI1) && !defined(_C_VARINT_DISABLE_BMI2)
__attribute__((target("bmi,bmi2")))
retval_t decode_varint_uint32_bmi1_bmi2_v1(uint8_t const *const buffer) {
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
__attribute__((target("bmi")))
retval_t decode_varint_uint32_bmi1_v1(uint8_t const *const buffer) {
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

// ---------------------------------------------------------------------------
// SSSE3 + BMI1 implementations (pshufb/pmaddubsw + tzcnt; lddqu is SSE3)
// ---------------------------------------------------------------------------

#if !defined(_C_VARINT_DISABLE_SSSE3) && !defined(_C_VARINT_DISABLE_BMI1)
/*
static __m128i redirect_masks[17] = {
    _mm_set_epi8(0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF), //  0 - INVALID
    _mm_set_epi8(0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x0), //  1
    _mm_set_epi8(0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                 0xFF, 0xFF, 0xFF, 0xFF, 0x01, 0x00), //  2
    _mm_set_epi8(0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                 0xFF, 0xFF, 0xFF, 0x02, 0x01, 0x00), //  3
    _mm_set_epi8(0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                 0xFF, 0xFF, 0x03, 0x02, 0x01, 0x00), //  4
    _mm_set_epi8(0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                 0xFF, 0x04, 0x03, 0x02, 0x01, 0x00), //  5
    _mm_set_epi8(0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                 0x05, 0x04, 0x03, 0x02, 0x01, 0x00), //  6
    _mm_set_epi8(0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x06,
                 0x05, 0x04, 0x03, 0x02, 0x01, 0x00), //  7
    _mm_set_epi8(0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x07, 0x06,
                 0x05, 0x04, 0x03, 0x02, 0x01, 0x00), //  8
    _mm_set_epi8(0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x08, 0x07, 0x06,
                 0x05, 0x04, 0x03, 0x02, 0x01, 0x00), //  9
    _mm_set_epi8(0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x09, 0x08, 0x07, 0x06,
                 0x05, 0x04, 0x03, 0x02, 0x01, 0x00), //  10
    _mm_set_epi8(0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF), //  11 - INVALID
    _mm_set_epi8(0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF), //  12 - INVALID
    _mm_set_epi8(0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF), //  13 - INVALID
    _mm_set_epi8(0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF), //  14 - INVALID
    _mm_set_epi8(0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF), //  15 - INVALID
    _mm_set_epi8(0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF), //  16 - INVALID
};

*/
// pshufb masks indexed by varint length: row n keeps the first n bytes in
// place and zeroes the rest (an index with the top bit set yields 0). Rows 0
// and 11-17 are not valid varint lengths and zero every byte; 17 is the
// largest index the decoder can compute (no terminator in 16 bytes).
static const uint8_t redirect_masks[18][16] = {
    {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
     0xFF, 0xFF, 0xFF, 0xFF}, //  0 - INVALID
    {0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
     0xFF, 0xFF, 0xFF, 0xFF}, //  1
    {0x00, 0x01, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
     0xFF, 0xFF, 0xFF, 0xFF}, //  2
    {0x00, 0x01, 0x02, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
     0xFF, 0xFF, 0xFF, 0xFF}, //  3
    {0x00, 0x01, 0x02, 0x03, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
     0xFF, 0xFF, 0xFF, 0xFF}, //  4
    {0x00, 0x01, 0x02, 0x03, 0x04, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
     0xFF, 0xFF, 0xFF, 0xFF}, //  5
    {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
     0xFF, 0xFF, 0xFF, 0xFF}, //  6
    {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
     0xFF, 0xFF, 0xFF, 0xFF}, //  7
    {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0xFF, 0xFF, 0xFF, 0xFF,
     0xFF, 0xFF, 0xFF, 0xFF}, //  8
    {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0xFF, 0xFF, 0xFF,
     0xFF, 0xFF, 0xFF, 0xFF}, //  9
    {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0xFF, 0xFF,
     0xFF, 0xFF, 0xFF, 0xFF}, //  10
    {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
     0xFF, 0xFF, 0xFF, 0xFF}, //  11 - INVALID
    {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
     0xFF, 0xFF, 0xFF, 0xFF}, //  12 - INVALID
    {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
     0xFF, 0xFF, 0xFF, 0xFF}, //  13 - INVALID
    {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
     0xFF, 0xFF, 0xFF, 0xFF}, //  14 - INVALID
    {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
     0xFF, 0xFF, 0xFF, 0xFF}, //  15 - INVALID
    {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
     0xFF, 0xFF, 0xFF, 0xFF}, //  16 - INVALID
    {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
     0xFF, 0xFF, 0xFF, 0xFF}, //  17 - INVALID
};

__attribute__((target("ssse3,bmi"))) retval_t
decode_varint_uint32_ssse3_bmi1_v1(const uint8_t *const buffer) {
  __m128i byts = _mm_lddqu_si128((__m128i const *)buffer);
  int mask = _mm_movemask_epi8(byts);
  int length = _tzcnt_u32(~mask) + 1;
  // int sanitized_mask = mask & ~(-(1 << (length + 1)));
  __m128i masked_byts =
      _mm_shuffle_epi8(
          byts, _mm_loadu_si128((__m128i const *const)redirect_masks[length])) &
      _mm_set_epi8(0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F,
                   0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F);
  __m128i stage1 =
      _mm_maddubs_epi16(_mm_set_epi8(128u, 1, 128u, 1, 128u, 1, 128u, 1, 128u,
                                     1, 128u, 1, 128u, 1, 128u, 1),
                        masked_byts);

  __m128i stage2 = _mm_madd_epi16(
      stage1, _mm_set_epi16(1 << 14, 1, 1 << 14, 1, 1 << 14, 1, 1 << 14, 1));

  uint64_t low64 = _mm_cvtsi128_si64(stage2);
  uint32_t low1 = low64 >> 32;
  uint64_t low0 = (low64 << 32) >> 32;
  return (retval_t){.value = (low0 + (low1 << 28)), .length = length};
}

#endif
