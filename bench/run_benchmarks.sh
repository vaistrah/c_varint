#!/usr/bin/env bash
# Builds the benchmark once, with every implementation the build host's CPU
# supports (CMake auto-detection), and runs it.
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

# Pin to one CPU, if possible, to reduce noise.
pin=()
if command -v taskset >/dev/null 2>&1; then
  pin=(taskset -c 2)
fi

cmake -S "$src" -B "$out" -DCMAKE_BUILD_TYPE=Release \
  -DC_VARINT_BUILD_TESTS=OFF -DC_VARINT_INSTALL=OFF \
  -DC_VARINT_BUILD_BENCHMARKS=ON >/dev/null
cmake --build "$out" --target bench_c_varint >/dev/null

results="$out/results.txt"
"${pin[@]}" "$out/bench/bench_c_varint" -n "$count" -r "$repeats" \
  2>&1 | tee "$results"

echo "results written to $results" >&2
