#!/usr/bin/env bash
# Builds the benchmark once, with every implementation the build host's CPU
# supports (CMake auto-detection), and runs it. The benchmark pins itself to
# one CPU (the highest allowed one unless -c is given; -c none disables it).
#
# Usage: bench/run_benchmarks.sh [-n count] [-r repeats] [-c cpu|none] [-o outdir]
#   defaults: -n 1000000 -r 100 -o build-bench
set -euo pipefail

count=1000000
repeats=100
src=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
out="$src/build-bench"
cpu=()

while getopts "n:r:c:o:" opt; do
  case $opt in
    n) count=$OPTARG ;;
    r) repeats=$OPTARG ;;
    c) cpu=(-c "$OPTARG") ;;
    o) out=$OPTARG ;;
    *) echo "usage: $0 [-n count] [-r repeats] [-c cpu|none] [-o outdir]" >&2; exit 2 ;;
  esac
done

cmake -S "$src" -B "$out" -DCMAKE_BUILD_TYPE=Release \
  -DC_VARINT_BUILD_TESTS=OFF -DC_VARINT_INSTALL=OFF \
  -DC_VARINT_BUILD_BENCHMARKS=ON >/dev/null
cmake --build "$out" --target bench_c_varint >/dev/null

results="$out/results.txt"
"$out/bench/bench_c_varint" -n "$count" -r "$repeats" "${cpu[@]}" \
  2>&1 | tee "$results"

echo "results written to $results" >&2
