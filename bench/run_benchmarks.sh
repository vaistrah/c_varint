#!/usr/bin/env bash
# Builds the benchmark in each _C_VARINT_DISABLE_* configuration and runs
# each build once. "default" uses the paths CMake detected for this CPU.
#
# Usage: bench/run_benchmarks.sh [-n count] [-r repeats] [-o outdir]
#   defaults: -n 1000000 -r 100 -o build-bench
set -euo pipefail

count=1000000
repeats=100
src=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
out="$src/build-bench"

while getopts "n:r:o:" opt; do
  case $opt in
    n) count=$OPTARG ;;
    r) repeats=$OPTARG ;;
    o) out=$OPTARG ;;
    *) echo "usage: $0 [-n count] [-r repeats] [-o outdir]" >&2; exit 2 ;;
  esac
done

# name:cmake flags
builds=(
  "default:"
  "no-bmi2:-DC_VARINT_DISABLE_BMI2=ON"
  "no-bmi1:-DC_VARINT_DISABLE_BMI1=ON"
)

# Pin to one CPU, if possible, to reduce noise.
pin=()
if command -v taskset >/dev/null 2>&1; then
  pin=(taskset -c 2)
fi

mkdir -p "$out"
results="$out/results.txt"
: >"$results"

for b in "${builds[@]}"; do
  name=${b%%:*}
  flags=${b#*:}
  dir="$out/$name"
  # shellcheck disable=SC2086 # $flags is intentionally word-split
  cmake -S "$src" -B "$dir" -DCMAKE_BUILD_TYPE=Release \
    -DC_VARINT_BUILD_TESTS=OFF -DC_VARINT_INSTALL=OFF \
    -DC_VARINT_BUILD_BENCHMARKS=ON $flags >/dev/null
  cmake --build "$dir" --target bench_c_varint >/dev/null
done

first=1
for b in "${builds[@]}"; do
  name=${b%%:*}
  hdr=()
  if [[ $first == 1 ]]; then hdr=(-H); first=0; fi
  "${pin[@]}" "$out/$name/bench/bench_c_varint" \
    -n "$count" -r "$repeats" "${hdr[@]}"
done 2>&1 | tee "$results"

echo "results written to $results" >&2
