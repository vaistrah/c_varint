#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
  uint64_t value;
  uint8_t length;
} retval_t;

int64_t zigzag_decode(uint64_t value);
int32_t decode_zigzag_int(uint32_t a);
uint32_t encode_zigzag_int(int32_t a);
int64_t decode_zigzag_long(uint64_t a);
uint64_t encode_zigzag_long(int64_t a);

// retval_t decode_varint_loop_v1(const uint8_t *buffer);
// retval_t decode_varint_loop_v2(const uint8_t *buffer);

// Writes up to 10 bytes to out.
// uint8_t encode_varint_loop_v1(uint64_t value, uint8_t *out, uint8_t *len);

// Always reads 8 bytes from buffer.
// retval_t decode_uint32_bmi1_v1(const uint8_t *buffer);

// Always reads 16 bytes from buffer.
// retval_t decode_uint64_bmi1_v1(const uint8_t *buffer);

uint64_t raw_bytes_to_u64(uint64_t a, uint64_t b);
uint32_t raw_bytes_to_u32(uint64_t a);

retval_t decode_varint_uint32(const uint8_t *buffer);
retval_t decode_varint_uint64(const uint8_t *buffer);

#ifdef __cplusplus
}
#endif
