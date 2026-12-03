// Decode throughput benchmark for c_varint.
//
// Encodes N varints (default 1,000,000) into one contiguous buffer and times
// how long it takes to decode the whole buffer front to back, advancing by
// each result's .length (as a real parser would). Every pass is checked
// against the expected checksum.
//
// Output: one whitespace-separated row per (data set, decoder). The first
// two columns are the build configuration (_C_VARINT_DISABLE_* macros) and
// the GLIBC_TUNABLES value, so rows from several runs can be combined.
//
// Usage: bench_c_varint [-n count] [-r repeats] [-H]
//   -H  print the column header row first

#define _GNU_SOURCE
#include "c_varint.h"
#include "c_varint_internal.h"

#include <dlfcn.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

typedef retval_t (*decode_fn)(const uint8_t *);

enum { PAD = 16 }; // the fast paths read up to 16 bytes past the start
enum { WARMUP = 3 };

// ---------------------------------------------------------------------------
// Build configuration and dispatch introspection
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

// Name of the implementation the ifunc `sym` resolves to. dlsym runs the
// resolver, so this reflects what the process actually dispatches to.
static const char *resolved_name(const char *sym) {
  void *p = dlsym(RTLD_DEFAULT, sym);
  if (!p)
    return "unknown";
  for (size_t i = 0; i < NVARIANTS; ++i)
    if ((void *)k_variants[i].fn == p)
      return k_variants[i].name;
  return "unknown";
}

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

static int bench_one(const dataset_spec_t *spec, const dataset_t *d,
                     const char *decoder, decode_fn fn, int repeats,
                     const char *tunables) {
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
  const double best = t[0], median = t[repeats / 2];
  const double n = (double)d->count;
  printf("%-16s %-28s %-10s %-34s %8.3f %8.3f %9.1f %9.1f %s\n", build_label(),
         tunables, spec->name, decoder, best / n, median / n, n / best * 1e3,
         (double)d->bytes / best * 1e3, ok ? "ok" : "CHECKSUM-MISMATCH");
  free(t);
  return ok;
}

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------

int main(int argc, char **argv) {
  size_t count = 1000000;
  int repeats = 20;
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

  const char *tunables = getenv("GLIBC_TUNABLES");
  if (!tunables || !*tunables)
    tunables = "(unset)";

  __builtin_cpu_init();
  fprintf(stderr,
          "# build=%s GLIBC_TUNABLES=%s cpu: bmi=%d bmi2=%d | "
          "decode_varint_uint32 -> %s, decode_varint_uint64 -> %s | "
          "n=%zu repeats=%d\n",
          build_label(), tunables, !!__builtin_cpu_supports("bmi"),
          !!__builtin_cpu_supports("bmi2"),
          resolved_name("decode_varint_uint32"),
          resolved_name("decode_varint_uint64"), count, repeats);

  if (header)
    printf("%-16s %-28s %-10s %-34s %8s %8s %9s %9s %s\n", "build",
           "GLIBC_TUNABLES", "dataset", "decoder", "ns(min)", "ns(med)",
           "Mvar/s", "MB/s", "check");

  const int has_bmi = __builtin_cpu_supports("bmi");
  const int has_bmi2 = __builtin_cpu_supports("bmi2");

  char label[64];
  int ok = 1;
  for (size_t s = 0; s < sizeof k_datasets / sizeof k_datasets[0]; ++s) {
    const dataset_spec_t *spec = &k_datasets[s];
    dataset_t d = build_dataset(spec, count);

    // Public ifunc entry point, tagged with what it resolved to.
    const char *pub = spec->u32 ? "decode_varint_uint32" : "decode_varint_uint64";
    snprintf(label, sizeof label, "%s[%s]", spec->u32 ? "ifunc_u32" : "ifunc_u64",
             resolved_name(pub));
    ok &= bench_one(spec, &d, label,
                    spec->u32 ? decode_varint_uint32 : decode_varint_uint64,
                    repeats, tunables);

    // Every compiled-in variant that is valid for this data set and CPU.
    for (size_t v = 0; v < NVARIANTS; ++v) {
      const variant_t *var = &k_variants[v];
      if (var->u32 && !spec->u32)
        continue;
      if (strstr(var->name, "bmi1") && !has_bmi)
        continue;
      if (strstr(var->name, "bmi2") && !has_bmi2)
        continue;
      ok &= bench_one(spec, &d, var->name, var->fn, repeats, tunables);
    }
    free(d.buf);
  }
  return ok ? 0 : 1;
}
