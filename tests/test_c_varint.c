#include "c_varint.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

// ---------------------------------------------------------------------------
// Minimal test harness
// ---------------------------------------------------------------------------
static int g_failures = 0;
static int g_checks = 0;

#define CHECK_EQ_U(ctx, got, want)                                             \
  do {                                                                         \
    ++g_checks;                                                                \
    const uint64_t got_ = (uint64_t)(got);                                     \
    const uint64_t want_ = (uint64_t)(want);                                   \
    if (got_ != want_) {                                                       \
      ++g_failures;                                                            \
      fprintf(stderr,                                                          \
              "%s:%d: [%s] %s: got 0x%016" PRIx64 ", want 0x%016" PRIx64 "\n", \
              __FILE__, __LINE__, (ctx), #got, got_, want_);                   \
    }                                                                          \
  } while (0)

#define CHECK_EQ_I(ctx, got, want)                                             \
  do {                                                                         \
    ++g_checks;                                                                \
    const int64_t got_ = (int64_t)(got);                                       \
    const int64_t want_ = (int64_t)(want);                                     \
    if (got_ != want_) {                                                       \
      ++g_failures;                                                            \
      fprintf(stderr, "%s:%d: [%s] %s: got %" PRId64 ", want %" PRId64 "\n",   \
              __FILE__, __LINE__, (ctx), #got, got_, want_);                   \
    }                                                                          \
  } while (0)

typedef retval_t (*decode_fn)(const uint8_t *);

// ---------------------------------------------------------------------------
// Reference helpers
// ---------------------------------------------------------------------------

// The fast decoders read 8 or 16 bytes, so every buffer gets plenty of
// zero padding after the encoded varint.
enum { BUF_SIZE = 32 };

static unsigned ref_encode(uint64_t v, uint8_t out[BUF_SIZE]) {
  memset(out, 0, BUF_SIZE);
  unsigned n = 0;
  while (v >= 0x80) {
    out[n++] = (uint8_t)(v | 0x80);
    v >>= 7;
  }
  out[n++] = (uint8_t)v;
  return n;
}

static uint64_t ref_raw_bytes_to_u64(uint64_t a, uint64_t b) {
  uint64_t r = 0;
  for (unsigned i = 0; i < 8; ++i)
    r |= ((a >> (8 * i)) & 0x7f) << (7 * i);
  r |= (b & 0x7f) << 56;
  r |= ((b >> 8) & 1) << 63;
  return r;
}

static uint32_t ref_raw_bytes_to_u32(uint64_t a) {
  uint64_t r = 0;
  for (unsigned i = 0; i < 4; ++i)
    r |= ((a >> (8 * i)) & 0x7f) << (7 * i);
  r |= ((a >> 32) & 0x0f) << 28;
  return (uint32_t)r;
}

static uint64_t xorshift64(uint64_t *s) {
  uint64_t x = *s;
  x ^= x << 13;
  x ^= x >> 7;
  x ^= x << 17;
  return *s = x;
}

// Interesting values: 0, 1, small classics, and every 2^k-1 / 2^k boundary.
static size_t build_u64_values(uint64_t *out, size_t cap) {
  size_t n = 0;
  const uint64_t fixed[] = {0, 1, 2, 127, 128, 255, 256, 300, 16383, 16384};
  for (size_t i = 0; i < sizeof fixed / sizeof fixed[0] && n < cap; ++i)
    out[n++] = fixed[i];
  for (unsigned k = 1; k < 64 && n + 2 <= cap; ++k) {
    out[n++] = (UINT64_C(1) << k) - 1;
    out[n++] = UINT64_C(1) << k;
  }
  if (n < cap)
    out[n++] = UINT64_MAX;
  uint64_t seed = 0x9e3779b97f4a7c15ull;
  while (n < cap) {
    // Spread random values over all bit widths.
    const uint64_t r = xorshift64(&seed);
    out[n++] = r >> (xorshift64(&seed) % 64);
  }
  return n;
}

enum { NVALUES = 512 };

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

static void test_zigzag(void) {
  static const struct {
    int32_t s;
    uint32_t u;
  } i32[] = {{0, 0},
             {-1, 1},
             {1, 2},
             {-2, 3},
             {2, 4},
             {INT32_MAX, UINT32_MAX - 1},
             {INT32_MIN, UINT32_MAX}};
  for (size_t i = 0; i < sizeof i32 / sizeof i32[0]; ++i) {
    CHECK_EQ_U("zigzag32", encode_zigzag_int(i32[i].s), i32[i].u);
    CHECK_EQ_I("zigzag32", decode_zigzag_int(i32[i].u), i32[i].s);
  }

  static const struct {
    int64_t s;
    uint64_t u;
  } i64[] = {{0, 0},
             {-1, 1},
             {1, 2},
             {-2, 3},
             {2, 4},
             {INT64_MAX, UINT64_MAX - 1},
             {INT64_MIN, UINT64_MAX}};
  for (size_t i = 0; i < sizeof i64 / sizeof i64[0]; ++i) {
    CHECK_EQ_U("zigzag64", encode_zigzag_long(i64[i].s), i64[i].u);
    CHECK_EQ_I("zigzag64", decode_zigzag_long(i64[i].u), i64[i].s);
    CHECK_EQ_I("zigzag_decode", zigzag_decode(i64[i].u), i64[i].s);
  }

  uint64_t seed = 12345;
  for (int i = 0; i < 1000; ++i) {
    const uint64_t r = xorshift64(&seed);
    const int32_t s32 = (int32_t)(uint32_t)r;
    const int64_t s64 = (int64_t)r;
    CHECK_EQ_I("zigzag32 roundtrip", decode_zigzag_int(encode_zigzag_int(s32)),
               s32);
    CHECK_EQ_I("zigzag64 roundtrip",
               decode_zigzag_long(encode_zigzag_long(s64)), s64);
  }
}

static void test_raw_bytes(void) {
  uint64_t seed = 0xdeadbeefcafef00dull;
  for (int i = 0; i < 10000; ++i) {
    const uint64_t a = xorshift64(&seed);
    const uint64_t b = xorshift64(&seed) & 0x1ff; // only 9 bits are consumed
    const uint64_t want64 = ref_raw_bytes_to_u64(a, b);
    const uint32_t want32 = ref_raw_bytes_to_u32(a);
    CHECK_EQ_U("raw_bytes_to_u64", raw_bytes_to_u64(a, b), want64);
    CHECK_EQ_U("raw_bytes_to_u32", raw_bytes_to_u32(a), want32);
    CHECK_EQ_U("raw_bytes_to_u64_bitwise_v1", raw_bytes_to_u64_bitwise_v1(a, b),
               want64);
    CHECK_EQ_U("raw_bytes_to_u64_bitwise_v1 b=0",
               raw_bytes_to_u64_bitwise_v1(a, 0), ref_raw_bytes_to_u64(a, 0));
    CHECK_EQ_U("raw_bytes_to_u32_bitwise_v1", raw_bytes_to_u32_bitwise_v1(a),
               want32);
#if defined(_C_VARINT_HAVE_BMI2)
    CHECK_EQ_U("raw_bytes_to_u64_bmi2_v1", raw_bytes_to_u64_bmi2_v1(a, b),
               want64);
    CHECK_EQ_U("raw_bytes_to_u32_bmi2_v1", raw_bytes_to_u32_bmi2_v1(a), want32);
#endif
  }
#if !defined(_C_VARINT_HAVE_BMI2)
  printf("skipping bmi2 raw_bytes variants: disabled at build time\n");
#endif
}

static void check_decoder_u32(const char *name, decode_fn fn,
                              const uint64_t *values, size_t n) {
  uint8_t buf[BUF_SIZE];
  for (size_t i = 0; i < n; ++i) {
    if (values[i] > UINT32_MAX)
      continue;
    const unsigned len = ref_encode(values[i], buf);
    const retval_t r = fn(buf);
    CHECK_EQ_U(name, r.value, values[i]);
    CHECK_EQ_U(name, r.length, len);
  }
}

static void check_decoder_u64(const char *name, decode_fn fn,
                              const uint64_t *values, size_t n) {
  uint8_t buf[BUF_SIZE];
  for (size_t i = 0; i < n; ++i) {
    const unsigned len = ref_encode(values[i], buf);
    const retval_t r = fn(buf);
    CHECK_EQ_U(name, r.value, values[i]);
    CHECK_EQ_U(name, r.length, len);
  }
}

static void check_decoder_u32_garbage_tail(const char *name, decode_fn fn,
                                           const uint64_t *values, size_t n) {
  // Bytes after the varint must not affect the result.
  uint8_t buf[BUF_SIZE];
  for (size_t i = 0; i < n; ++i) {
    if (values[i] > UINT32_MAX)
      continue;
    const unsigned len = ref_encode(values[i], buf);
    memset(buf + len, 0xff, BUF_SIZE - len);
    const retval_t r = fn(buf);
    CHECK_EQ_U(name, r.value, values[i]);
    CHECK_EQ_U(name, r.length, len);
  }
}

static void check_decoder_u64_garbage_tail(const char *name, decode_fn fn,
                                           const uint64_t *values, size_t n) {
  // Bytes after the varint must not affect the result.
  uint8_t buf[BUF_SIZE];
  for (size_t i = 0; i < n; ++i) {
    const unsigned len = ref_encode(values[i], buf);
    memset(buf + len, 0xff, BUF_SIZE - len);
    const retval_t r = fn(buf);
    CHECK_EQ_U(name, r.value, values[i]);
    CHECK_EQ_U(name, r.length, len);
  }
}

static void test_decode(void) {
  uint64_t values[NVALUES];
  const size_t n = build_u64_values(values, NVALUES);

  check_decoder_u32("decode_varint_uint32", decode_varint_uint32, values, n);
  check_decoder_u64("decode_varint_uint64", decode_varint_uint64, values, n);
  check_decoder_u64_garbage_tail("decode_varint_uint64 tail",
                                 decode_varint_uint64, values, n);

  check_decoder_u64("loop_v1", decode_varint_loop_v1, values, n);
  check_decoder_u64("loop_v2", decode_varint_loop_v2, values, n);
  check_decoder_u64_garbage_tail("loop_v1 tail", decode_varint_loop_v1, values,
                                 n);
  check_decoder_u64_garbage_tail("loop_v2 tail", decode_varint_loop_v2, values,
                                 n);

#if defined(_C_VARINT_HAVE_BMI1)
  check_decoder_u32("uint32_bmi1_v1", decode_varint_uint32_bmi1_v1, values, n);
  check_decoder_u64("uint64_bmi1_v1", decode_varint_uint64_bmi1_v1, values, n);
  check_decoder_u64_garbage_tail("uint64_bmi1_v1 tail",
                                 decode_varint_uint64_bmi1_v1, values, n);

  uint8_t buf[BUF_SIZE];
  for (size_t i = 0; i < n; ++i) {
    if (values[i] > UINT32_MAX)
      continue;
    const unsigned len = ref_encode(values[i], buf);
    CHECK_EQ_U("bytecnt_uint32_bmi1_v1", bytecnt_uint32_bmi1_v1(buf), len);
  }
#else
  printf("skipping bmi1 variants: disabled at build time\n");
#endif

#if defined(_C_VARINT_HAVE_BMI1_BMI2)
  check_decoder_u32("uint32_bmi1_bmi2_v1", decode_varint_uint32_bmi1_bmi2_v1,
                    values, n);
  check_decoder_u64("uint64_bmi1_bmi2_v1", decode_varint_uint64_bmi1_bmi2_v1,
                    values, n);
  check_decoder_u64_garbage_tail("uint64_bmi1_bmi2_v1 tail",
                                 decode_varint_uint64_bmi1_bmi2_v1, values, n);
#else
  printf("skipping bmi1+bmi2 variants: disabled at build time\n");
#endif

#if defined(_C_VARINT_HAVE_SSSE3_BMI1)
  check_decoder_u32("uint32_ssse3_bmi1_v1", decode_varint_uint32_ssse3_bmi1_v1,
                    values, n);
  check_decoder_u32_garbage_tail("uint32_ssse3_bmi1_v1 tail",
                                 decode_varint_uint32_ssse3_bmi1_v1, values, n);
#else
  printf("skipping ssse3+bmi1 variants: disabled at build time\n");
#endif
}

static void test_encode(void) {
  uint64_t values[NVALUES];
  const size_t n = build_u64_values(values, NVALUES);
  uint8_t want[BUF_SIZE];
  uint8_t got[BUF_SIZE];
  for (size_t i = 0; i < n; ++i) {
    const unsigned want_len = ref_encode(values[i], want);
    memset(got, 0, sizeof got);
    uint8_t len = 0;
    const uint8_t ret = encode_varint_loop_v1(values[i], got, &len);
    CHECK_EQ_U("encode_varint_loop_v1 ret", ret, want_len);
    CHECK_EQ_U("encode_varint_loop_v1 len", len, want_len);
    CHECK_EQ_U("encode_varint_loop_v1 bytes", memcmp(got, want, sizeof got), 0);

    const retval_t r = decode_varint_loop_v1(got);
    CHECK_EQ_U("encode/decode roundtrip", r.value, values[i]);
    CHECK_EQ_U("encode/decode roundtrip", r.length, want_len);
  }
}

int main(void) {
  test_zigzag();
  test_raw_bytes();
  test_decode();
  test_encode();

  if (g_failures) {
    fprintf(stderr, "FAILED: %d of %d checks\n", g_failures, g_checks);
    return 1;
  }
  printf("OK: %d checks passed\n", g_checks);
  return 0;
}
