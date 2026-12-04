// Decode throughput benchmark for c_varint.
//
// Encodes N varints (default 1,000,000) into one contiguous buffer and times
// how long it takes to decode the whole buffer front to back, advancing by
// each result's .length (as a real parser would). Every pass is checked
// against the expected checksum.
//
// Output: one whitespace-separated row per (data set, decoder). The first
// column is the build configuration (_C_VARINT_DISABLE_* macros), so rows
// from several builds can be combined.
// Timing columns are ns per varint over the timed passes (warm-up passes
// excluded): mean, sample std-dev, and nearest-rank p95/p99. Throughput
// columns use the mean pass time.
//
// Usage: bench_c_varint [-n count] [-r repeats] [-H]   (defaults: 1000000, 100)
//   -H  print the column header row first

#include "c_varint.h"

#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

typedef retval_t (*decode_fn)(const uint8_t *);

enum { PAD = 16 }; // the fast paths read up to 16 bytes past the start
enum { WARMUP = 3 };

// ---------------------------------------------------------------------------
// Build configuration
// ---------------------------------------------------------------------------

static const char *build_label(void) {
#if defined(_C_VARINT_DISABLE_BMI1) && defined(_C_VARINT_DISABLE_BMI2)
  return "no-bmi1,no-bmi2";
#elif defined(_C_VARINT_DISABLE_BMI1)
  return "no-bmi1";
#elif defined(_C_VARINT_DISABLE_BMI2)
  return "no-bmi2";
#else
  return "default";
#endif
}

typedef struct {
  const char *name;
  decode_fn fn;
  int u32; // 1 = only valid for values that fit in uint32
} variant_t;

static const variant_t k_variants[] = {
    {"loop_v1", decode_varint_loop_v1, 0},
    {"loop_v2", decode_varint_loop_v2, 0},
#if defined(_C_VARINT_HAVE_BMI1)
    {"uint32_bmi1_v1", decode_varint_uint32_bmi1_v1, 1},
    {"uint64_bmi1_v1", decode_varint_uint64_bmi1_v1, 0},
#endif
#if defined(_C_VARINT_HAVE_BMI1_BMI2)
    {"uint32_bmi1_bmi2_v1", decode_varint_uint32_bmi1_bmi2_v1, 1},
    {"uint64_bmi1_bmi2_v1", decode_varint_uint64_bmi1_bmi2_v1, 0},
#endif
};
enum { NVARIANTS = sizeof k_variants / sizeof k_variants[0] };

// The implementation the decode_varint_uint32/uint64 aliases call; this
// mirrors the #if chain in c_varint.h.
#if defined(_C_VARINT_HAVE_BMI1_BMI2)
#define ALIAS_U32 "uint32_bmi1_bmi2_v1"
#define ALIAS_U64 "uint64_bmi1_bmi2_v1"
#elif defined(_C_VARINT_HAVE_BMI1)
#define ALIAS_U32 "uint32_bmi1_v1"
#define ALIAS_U64 "uint64_bmi1_v1"
#else
#define ALIAS_U32 "loop_v1"
#define ALIAS_U64 "loop_v1"
#endif

// The aliases are static inline; wrap them so they can be timed through the
// same function pointer as the variants.
static retval_t alias_u32(const uint8_t *p) { return decode_varint_uint32(p); }
static retval_t alias_u64(const uint8_t *p) { return decode_varint_uint64(p); }

// ---------------------------------------------------------------------------
// Data sets
// ---------------------------------------------------------------------------

static uint64_t xorshift64(uint64_t *s) {
  uint64_t x = *s;
  x ^= x << 13;
  x ^= x >> 7;
  x ^= x << 17;
  return *s = x;
}

// A random value whose varint encoding is exactly `len` bytes (1..10), and
// at most `max_bits` bits wide.
static uint64_t value_with_len(uint64_t *seed, unsigned len,
                               unsigned max_bits) {
  const unsigned hi = len * 7 < max_bits ? len * 7 : max_bits; // exclusive
  const unsigned lo = (len - 1) * 7;                            // inclusive
  uint64_t v = xorshift64(seed);
  if (hi < 64)
    v &= (UINT64_C(1) << hi) - 1;
  if (len > 1)
    v |= UINT64_C(1) << lo; // force the top bit so the length is exact
  return v;
}

typedef struct {
  const char *name;
  int u32;         // values fit in uint32
  unsigned minlen; // encoded length range, inclusive
  unsigned maxlen;
} dataset_spec_t;

static const dataset_spec_t k_datasets[] = {
    {"u64-mixed", 0, 1, 10},
    {"u32-mixed", 1, 1, 5},
    {"1-byte", 1, 1, 1},
    {"max-len", 0, 10, 10},
};

typedef struct {
  uint8_t *buf;
  size_t bytes; // encoded size, excluding padding
  uint64_t checksum;
  size_t count;
} dataset_t;

static dataset_t build_dataset(const dataset_spec_t *spec, size_t count) {
  dataset_t d = {.count = count};
  d.buf = calloc(count * 10 + PAD, 1);
  if (!d.buf) {
    perror("calloc");
    exit(1);
  }
  uint64_t seed = 0x9e3779b97f4a7c15ull;
  const unsigned span = spec->maxlen - spec->minlen + 1;
  for (size_t i = 0; i < count; ++i) {
    const unsigned len =
        spec->minlen + (unsigned)(xorshift64(&seed) % span);
    const uint64_t v = value_with_len(&seed, len, spec->u32 ? 32 : 64);
    uint8_t n;
    encode_varint_loop_v1(v, d.buf + d.bytes, &n);
    d.bytes += n;
    d.checksum += v;
  }
  return d;
}

// ---------------------------------------------------------------------------
// Timing
// ---------------------------------------------------------------------------

static double now_ns(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (double)ts.tv_sec * 1e9 + (double)ts.tv_nsec;
}

// Decodes the whole buffer once. Returns the checksum (sum of values) and
// stores the number of bytes consumed in *consumed.
__attribute__((noinline)) static uint64_t
decode_all(decode_fn fn, const uint8_t *p, size_t count, size_t *consumed) {
  const uint8_t *const start = p;
  uint64_t sum = 0;
  for (size_t i = 0; i < count; ++i) {
    const retval_t r = fn(p);
    sum += r.value;
    p += r.length;
  }
  *consumed = (size_t)(p - start);
  return sum;
}

static int cmp_double(const void *a, const void *b) {
  const double x = *(const double *)a, y = *(const double *)b;
  return (x > y) - (x < y);
}

// Nearest-rank percentile of `n` ascending-sorted samples, p in (0, 1].
static double percentile(const double *sorted, int n, double p) {
  int idx = (int)ceil(p * n) - 1;
  if (idx < 0)
    idx = 0;
  if (idx > n - 1)
    idx = n - 1;
  return sorted[idx];
}

static int bench_one(const dataset_spec_t *spec, const dataset_t *d,
                     const char *decoder, decode_fn fn, int repeats) {
  double *t = malloc(sizeof *t * (size_t)repeats);
  if (!t) {
    perror("malloc");
    exit(1);
  }
  int ok = 1;
  for (int i = 0; i < WARMUP + repeats; ++i) {
    size_t consumed;
    const double t0 = now_ns();
    const uint64_t sum = decode_all(fn, d->buf, d->count, &consumed);
    const double t1 = now_ns();
    if (sum != d->checksum || consumed != d->bytes)
      ok = 0;
    if (i >= WARMUP)
      t[i - WARMUP] = t1 - t0;
  }
  qsort(t, (size_t)repeats, sizeof *t, cmp_double);
  double sum = 0;
  for (int i = 0; i < repeats; ++i)
    sum += t[i];
  const double mean = sum / repeats;
  double ss = 0;
  for (int i = 0; i < repeats; ++i)
    ss += (t[i] - mean) * (t[i] - mean);
  const double sd = repeats > 1 ? sqrt(ss / (repeats - 1)) : 0.0;
  const double p95 = percentile(t, repeats, 0.95);
  const double p99 = percentile(t, repeats, 0.99);
  const double n = (double)d->count;
  printf("%-16s %-10s %-42s %8.3f %8.3f %8.3f %8.3f %9.1f %9.1f %s\n",
         build_label(), spec->name, decoder, mean / n, sd / n,
         p95 / n, p99 / n, n / mean * 1e3, (double)d->bytes / mean * 1e3,
         ok ? "ok" : "CHECKSUM-MISMATCH");
  free(t);
  return ok;
}

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------

int main(int argc, char **argv) {
  size_t count = 1000000;
  int repeats = 100;
  int header = 0;
  int opt;
  while ((opt = getopt(argc, argv, "n:r:H")) != -1) {
    switch (opt) {
    case 'n':
      count = strtoull(optarg, NULL, 10);
      break;
    case 'r':
      repeats = atoi(optarg);
      break;
    case 'H':
      header = 1;
      break;
    default:
      fprintf(stderr, "usage: %s [-n count] [-r repeats] [-H]\n", argv[0]);
      return 2;
    }
  }
  if (count == 0 || repeats <= 0) {
    fprintf(stderr, "count and repeats must be positive\n");
    return 2;
  }

  fprintf(stderr,
          "# build=%s | decode_varint_uint32 -> %s, decode_varint_uint64 -> %s"
          " | n=%zu repeats=%d\n",
          build_label(), ALIAS_U32, ALIAS_U64, count, repeats);

  if (header)
    printf("%-16s %-10s %-42s %8s %8s %8s %8s %9s %9s %s\n", "build",
           "dataset", "decoder", "ns(mean)", "ns(sd)", "ns(p95)", "ns(p99)",
           "Mvar/s", "MB/s", "check");

  int ok = 1;
  for (size_t s = 0; s < sizeof k_datasets / sizeof k_datasets[0]; ++s) {
    const dataset_spec_t *spec = &k_datasets[s];
    dataset_t d = build_dataset(spec, count);

    // Compile-time alias, tagged with the implementation it calls.
    if (spec->u32)
      ok &= bench_one(spec, &d, "decode_varint_uint32[" ALIAS_U32 "]",
                      alias_u32, repeats);
    else
      ok &= bench_one(spec, &d, "decode_varint_uint64[" ALIAS_U64 "]",
                      alias_u64, repeats);

    // Every compiled-in variant that is valid for this data set.
    for (size_t v = 0; v < NVARIANTS; ++v) {
      const variant_t *var = &k_variants[v];
      if (var->u32 && !spec->u32)
        continue;
      ok &= bench_one(spec, &d, var->name, var->fn, repeats);
    }
    free(d.buf);
  }
  return ok ? 0 : 1;
}
