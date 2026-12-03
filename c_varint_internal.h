#pragma once

// Internal implementation variants. They are exported from the library but
// are not part of the public API. Only the tests and benchmarks use this
// header, and it is not installed.
//
// The declarations follow the same _C_VARINT_DISABLE_* guards as
// c_varint.c. The _C_VARINT_HAVE_* macros tell callers which variants were
// compiled in.

#include "c_varint.h"

#ifdef __cplusplus
extern "C" {
#endif

retval_t decode_varint_loop_v1(const uint8_t *buffer);
retval_t decode_varint_loop_v2(const uint8_t *buffer);
uint8_t encode_varint_loop_v1(uint64_t value, uint8_t *out, uint8_t *len);
uint64_t gather7_swar(uint64_t a);

#if !defined(_C_VARINT_DISABLE_BMI1)
#define _C_VARINT_HAVE_BMI1 1
uint64_t bytecnt_uint32_bmi1_v1(const uint8_t *buffer);
retval_t decode_varint_uint32_bmi1_v1(const uint8_t *buffer);
retval_t decode_varint_uint64_bmi1_v1(const uint8_t *buffer);
#endif

#if !defined(_C_VARINT_DISABLE_BMI1) && !defined(_C_VARINT_DISABLE_BMI2)
#define _C_VARINT_HAVE_BMI1_BMI2 1
retval_t decode_varint_uint32_bmi1_bmi2_v1(const uint8_t *buffer);
retval_t decode_varint_uint64_bmi1_bmi2_v1(const uint8_t *buffer);
#endif

#ifdef __cplusplus
}
#endif
